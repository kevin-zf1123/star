#include "retas/score.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <random>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F&& f, const char* message) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
struct Temp {
    std::filesystem::path path;
    Temp() {
        static std::atomic<std::uint64_t> sequence{};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto random = std::random_device{}();
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            auto candidate = std::filesystem::temp_directory_path() /
                             ("paintman-score-" + std::to_string(stamp) + "-" + std::to_string(random) + "-" +
                              std::to_string(sequence.fetch_add(1)));
            if (std::filesystem::create_directory(candidate)) {
                path = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("Cannot create unique Score test temporary directory");
    }
    ~Temp() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};
struct CurrentDirectory {
    std::filesystem::path previous = std::filesystem::current_path();
    explicit CurrentDirectory(const std::filesystem::path& path) { std::filesystem::current_path(path); }
    ~CurrentDirectory() {
        std::error_code error;
        std::filesystem::current_path(previous, error);
    }
};
ScoreCell cel(std::string_view label, std::uint16_t marker = 1) {
    if (label.size() > 8)
        throw std::runtime_error("Invalid literal test cel label");
    ScoreCell result;
    result.marker = marker;
    std::copy(label.begin(), label.end(), result.label.begin());
    return result;
}
ScoreCell blank_with_tail(std::string_view label) {
    auto result = cel(label, 8);
    result.label[0] = 0;
    return result;
}
Bytes literal_hex(std::string_view text) {
    Bytes result;
    auto digit = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
    for (std::size_t i = 0; i < text.size(); i += 2)
        result.push_back(std::uint8_t(digit(text[i]) * 16 + digit(text[i + 1])));
    return result;
}
void copy_oracle(const ScoreData& native, std::vector<ScoreCell> primary, std::vector<ScoreCell> expected,
                 std::vector<ScoreCell> old = {}, bool enabled = true) {
    auto data = native;
    const auto frames = std::max<std::size_t>(4, primary.size());
    data.general.frame_count = std::int32_t(frames);
    for (auto* bank : {&data.primary_layers, &data.derived_layers})
        for (auto& layer : *bank)
            layer.cells.assign(frames, {});
    data.voice.assign(frames, Bytes(data.voice_stride));
    old.resize(frames);
    expected.resize(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        old[i].suffix = {};
        expected[i].suffix = old[i].suffix;
    }
    std::copy(primary.begin(), primary.end(), data.primary_layers[0].cells.begin());
    data.derived_layers[0].cells = old;
    data.derived_layers[0].field = enabled ? 1 : 0;
    auto output = data;
    output.derived_layers[0].cells = std::move(expected);
    ScoreDocument doc(data);
    check(doc.copy_cel_numbers() && doc.modified() && doc.can_undo(),
          "native cel-number copy is always one dirty command");
    check(doc.data() == output, "static native-source cel-number oracle");
    check(decode_score(encode_score(doc.data())) == output, "native output remains SXF serializable");
    doc.undo();
    check(doc.data() == data && !doc.modified() && !doc.can_undo() && doc.can_redo(),
          "cel-number copy undo restores original cell rectangle");
    doc.redo();
    check(doc.data() == output && doc.modified(), "cel-number copy redo restores transformed rectangle");
}
}  // namespace
int main() {
    try {
        Temp temp;
        const auto fixture =
            std::filesystem::absolute(std::filesystem::u8path(__FILE__).parent_path() / "fixtures/score_synthetic.sxf");
        const auto bytes = read_file(fixture);
        auto doc = ScoreDocument::open(fixture);
        check(!doc.modified() && !doc.can_undo() && !doc.can_redo() && doc.path() == fixture,
              "open is clean with empty history");
        {
            auto sheet = doc;
            sheet.set_history_limit(1);
            sheet.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("2"));
            const auto checkpoint = sheet.data();
            sheet.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("3"));
            auto copy = sheet;
            copy.set_history_limit(1);
            copy.undo();
            check(copy.data() == checkpoint && !copy.can_undo() && copy.can_redo(),
                  "copies preserve sheet history depth");
            copy.set_history_limit(0);
            copy.copy_cel_numbers();
            check(!copy.can_undo() && !copy.can_redo() && copy.modified(), "disabled sheet history still commits");
            check(sheet.can_undo() && !sheet.can_redo() && !doc.can_undo(), "independent sheet histories");
        }
        const auto generation = doc.state_generation();
        check(!doc.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("1")) && doc.state_generation() == generation,
              "equal exposure no-op creates no history");
        check(doc.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("2")), "native primary exposure edits");
        auto expected = bytes;
        expected[133] = '2';
        check(encode_score(doc.data()) == expected, "single exposure changes exactly the native label byte");
        check(doc.modified() && doc.can_undo() && !doc.can_redo(), "exposure publishes one history step");
        doc.undo();
        check(!doc.modified() && encode_score(doc.data()) == bytes && !doc.can_undo() && doc.can_redo(),
              "Undo restores native bytes and clean revision");
        doc.redo();
        check(encode_score(doc.data()) == expected && doc.modified(), "Redo restores exposure");
        const auto saved = temp.path / std::filesystem::path(u8"摄影表.sxf");
        doc.save(saved);
        check(!doc.modified() && doc.can_undo() && doc.path() == saved, "save publishes path and retains history");
        auto reopen = ScoreDocument::open(saved);
        check(encode_score(reopen.data()) == expected && !reopen.modified(), "save reopen native Score");
        doc.undo();
        check(doc.modified() && encode_score(doc.data()) == bytes, "Undo after save is dirty");
        doc.redo();
        check(!doc.modified(), "Redo reaches saved revision");
        check(doc.clear_exposure(ScoreBank::Primary, 0, 0, 1), "clear exposure marker");
        expected[132] = 0;
        check(encode_score(doc.data()) == expected && doc.data().primary_layers[0].cells[0].label[0] == '2',
              "native clear preserves raw label bytes");
        doc.undo();
        check(!doc.modified() && doc.can_redo(), "clear is one undo step");
        check(doc.set_lane_visible(ScoreLane::Sound, true) && !doc.modified() && doc.can_redo(),
              "native visibility leaves dirty and redo untouched");
        doc.redo();
        check(doc.data().general.visibility[3] == 1, "content replay preserves current visibility");
        doc.undo();
        check(doc.rename_layer(1, ascii("BG")) && doc.data().primary_layers[1].name == ascii("BG") &&
                  doc.data().derived_layers[1].name == ascii("BG"),
              "rename changes both paired names");
        doc.undo();
        check(doc.data().primary_layers[1].name == ascii("B") && doc.data().general.visibility[3] == 1,
              "paired rename undo preserves visibility");
        doc.redo();
        check(doc.order_layers({5, 0, 1, 2, 3, 4}) && doc.data().primary_layers[0].name == ascii("F") &&
                  doc.data().derived_layers[0].name == ascii("F") && doc.data().general.current_layer == 1,
              "paired permutation tracks current layer");
        doc.undo();
        check(doc.data().general.current_layer == 0 && doc.data().primary_layers[1].name == ascii("BG"),
              "order undo restores pair and current layer");
        check(doc.set_exposure(ScoreBank::Derived, 2, 1, 3, ascii("A12")) &&
                  doc.data().primary_layers[2].cells[1].marker == 0,
              "derived range edits do not change primary");
        doc.undo();
        check(doc.data().derived_layers[2].cells[1].marker == 0, "range is one history step");
        doc.set_lane_visible(ScoreLane::Direction, false);
        doc.set_lane_visible(ScoreLane::Info, false);
        check(doc.set_direction(ascii("camera instruction"), 2) && doc.data().general.visibility[5] == 1 &&
                  doc.data().general.visibility[6] == 0,
              "direction edit reveals native mask20 lane only");
        doc.undo();
        check(doc.data().direction.empty() && doc.data().direction_mode == 2 && doc.data().general.visibility[5] == 1,
              "native direction undo restores text but preserves mode and reveal");
        doc.redo();
        check(doc.data().direction == ascii("camera instruction") && doc.data().direction_mode == 2,
              "native direction text redo");
        auto mode_doc = ScoreDocument::open(fixture);
        mode_doc.set_exposure(ScoreBank::Primary, 0, 1, 1, ascii("9"));
        mode_doc.set_direction(ascii("direction"), 3);
        mode_doc.undo();
        mode_doc.undo();
        check(mode_doc.data().direction_mode == 3 && mode_doc.data().direction.empty(),
              "older exposure replay also leaves native nonhistory mode current");
        doc.save(saved);
        reopen = ScoreDocument::open(saved);
        check(reopen.data().direction == ascii("camera instruction") && reopen.data().direction_mode == 2 &&
                  reopen.data().general.visibility[3] == 1,
              "direction and nondirty visibility persist");
        const auto stable = encode_score(doc.data());
        const auto stable_generation = doc.state_generation();
        const auto protected_path = temp.path / "protected.sxf";
        write_file_atomic(protected_path, ascii("old"));
        rejects([&] { doc.save(protected_path, [] { return true; }); }, "cancel save rejects");
        check(read_file(protected_path) == ascii("old") && doc.path() == saved && !doc.modified() &&
                  doc.state_generation() == stable_generation,
              "cancel preserves file identity revision and generation");
        rejects([&] { doc.save(temp.path / "missing" / "failed.sxf"); }, "I/O failure rejects save");
        check(doc.path() == saved && !doc.modified() && encode_score(doc.data()) == stable,
              "I/O failure leaves live model and history");
        rejects(
            [&] {
                doc.transact("throw", [](auto& data) {
                    data.direction = ascii("discarded");
                    throw std::runtime_error("test failure");
                });
            },
            "throwing candidate rejects");
        rejects([&] { doc.transact("bad", [](auto& data) { data.general.frame_count = -1; }); },
                "invalid candidate rejects");
        rejects([&] { doc.transact("nested", [&](auto&) { doc.rename_layer(0, ascii("nested")); }); },
                "nested edit rejects atomic transaction");
        check(encode_score(doc.data()) == stable && doc.state_generation() == stable_generation,
              "failed transactions preserve model history and revision");
        rejects([&] { doc.order_layers({0, 0, 1, 2, 3, 4}); }, "duplicate permutation rejects");
        rejects([&] { doc.set_exposure(ScoreBank::Primary, 0, 23, 2, ascii("3")); }, "range overflow rejects");
        rejects([&] { doc.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("123456789")); },
                "label overflow rejects without truncation");
        check(encode_score(doc.data()) == stable, "invalid edits are atomic");
        rejects(
            [&] {
                doc.save(protected_path, [&] {
                    doc.rename_layer(0, ascii("newer"));
                    return false;
                });
            },
            "save callback source mutation rejects stale publication");
        check(read_file(protected_path) == ascii("old") && doc.modified() &&
                  doc.data().primary_layers[0].name == ascii("newer") && doc.path() == saved,
              "stale save preserves newer edit and destination");
        doc.undo();
        check(encode_score(doc.data()) == stable && !doc.modified(), "callback edit remains independently undoable");
        auto extended = decode_score(bytes);
        extended.general.suffix = {0xa1};
        extended.general.scene[7] = 0xe2;
        extended.primary_layers[0].cell_stride = 11;
        for (auto& cell : extended.primary_layers[0].cells)
            cell.suffix = {0xa2};
        extended.voice_stride = 7;
        for (auto& voice : extended.voice)
            voice.push_back(0xa3);
        extended.sound_reference = ascii(":sound:voice.wav");
        extended.sound_suffix = {0xa4};
        extended.trailing = {0xa5};
        // Literal native FadeIn object: count1, type4, section40-byte base,
        // pencil count0. No semantic model is fabricated for its opaque fields.
        extended.objects = {0, 0, 0, 1, 0, 4, 0, 0, 0, 40};
        extended.objects.resize(50);
        extended.objects[11] = 4;
        extended.objects.insert(extended.objects.end(), {0, 0, 0, 0});
        ScoreDocument preserving(extended);
        check(preserving.set_exposure(ScoreBank::Primary, 0, 2, 1, ascii("42")),
              "edit Score containing opaque external data");
        auto decoded = decode_score(encode_score(preserving.data()));
        check(decoded.objects == extended.objects && decoded.sound_reference == extended.sound_reference &&
                  decoded.sound_suffix == extended.sound_suffix && decoded.voice == extended.voice &&
                  decoded.trailing == extended.trailing && decoded.general.scene == extended.general.scene &&
                  decoded.primary_layers[0].cells[2].suffix == Bytes{0xa2},
              "exposure edit preserves objects sound voice raw numbers and all extensions");
        const auto opaque_before = encode_score(preserving.data());
        rejects([&] { preserving.order_layers({1, 0, 2, 3, 4, 5}); }, "opaque object relocation rejects");
        rejects([&] { preserving.transact("discard object", [](auto& data) { data.objects = Bytes(8); }); },
                "unsupported object destruction rejects");
        rejects([&] { preserving.transact("sound bind", [](auto& data) { data.sound_reference.clear(); }); },
                "unsupported sound lifecycle rejects");
        check(encode_score(preserving.data()) == opaque_before,
              "unsupported operations preserve opaque data and history");
        preserving.undo();
        check(encode_score(preserving.data()) == encode_score(extended) && !preserving.modified(),
              "opaque document undo restores exact original");
        const auto sound_path = temp.path / "with-sound.sxf";
        write_file_atomic(sound_path, encode_score(extended));
        auto sound_doc = ScoreDocument::open(sound_path);
        sound_doc.rename_layer(0, ascii("sound preserved"));
        sound_doc.save(temp.path / "same-folder.sxf");
        check(ScoreDocument::open(temp.path / "same-folder.sxf").data().sound_reference == extended.sound_reference,
              "same-folder save retains sound reference interpretation");
        rejects([&] { sound_doc.save(temp.path / "other-folder" / "with-sound.sxf"); },
                "opaque relative sound relocation rejects");
        check(!sound_doc.modified() && sound_doc.path() == temp.path / "same-folder.sxf",
              "sound relocation failure preserves saved revision and identity");
        auto direction_extended = decode_score(bytes);
        direction_extended.direction_suffix = {0xa7, 0xa8};
        ScoreDocument direction_doc(direction_extended);
        const auto direction_bytes = encode_score(direction_doc.data());
        const auto direction_generation = direction_doc.state_generation();
        rejects(
            [&] {
                direction_doc.transact("drop mode and suffix", [](auto& data) {
                    data.direction_mode.reset();
                    data.direction_suffix.clear();
                });
            },
            "generic mode and extension removal rejects valid candidate");
        rejects([&] { direction_doc.transact("replace mode", [](auto& data) { data.direction_mode = 4; }); },
                "generic nonhistory mode replacement rejects");
        rejects([&] { direction_doc.transact("drop suffix", [](auto& data) { data.direction_suffix.clear(); }); },
                "generic opaque extension removal rejects");
        check(encode_score(direction_doc.data()) == direction_bytes &&
                  direction_doc.state_generation() == direction_generation && !direction_doc.can_undo() &&
                  !direction_doc.modified(),
              "rejected direction edits preserve bytes history and generation");
        check(
            direction_doc.transact("direction text", [](auto& data) { data.direction = ascii("direct generic edit"); }),
            "generic direction text edit is admitted with opaque extension");
        direction_doc.undo();
        check(encode_score(direction_doc.data()) == direction_bytes && !direction_doc.modified(),
              "generic text undo leaves valid mode extension pair and encodes exactly");
        direction_doc.redo();
        check(decode_score(encode_score(direction_doc.data())).direction == ascii("direct generic edit"),
              "generic text redo remains serializable");
        direction_doc.set_direction(ascii("dedicated direction edit"), 3);
        direction_doc.undo();
        auto restored_direction = decode_score(encode_score(direction_doc.data()));
        check(restored_direction.direction == ascii("direct generic edit") && restored_direction.direction_mode == 3 &&
                  restored_direction.direction_suffix == direction_extended.direction_suffix,
              "dedicated direction undo preserves current mode with original opaque extension");
        direction_doc.redo();
        check(decode_score(encode_score(direction_doc.data())).direction == ascii("dedicated direction edit"),
              "dedicated direction redo with extension remains valid");
        auto old_direction = decode_score(bytes);
        old_direction.direction_mode.reset();
        ScoreDocument old_doc(old_direction);
        rejects([&] { old_doc.transact("add mode", [](auto& data) { data.direction_mode = 3; }); },
                "generic mode presence upgrade rejects");
        check(old_doc.set_direction(ascii("upgraded direction"), 2),
              "dedicated command upgrades mode-absent native section");
        old_doc.undo();
        auto upgraded = decode_score(encode_score(old_doc.data()));
        check(upgraded.direction.empty() && upgraded.direction_mode == 2 && upgraded.direction_suffix.empty(),
              "mode-absent direction undo safely retains valid upgraded mode");
        ScoreDocument accepted(decode_score(bytes));
        const auto accepted_generation = accepted.state_generation();
        check(accepted.set_direction({}, 0) && accepted.modified() && accepted.can_undo() &&
                  accepted.state_generation() == accepted_generation + 1,
              "identical accepted native direction command appends dirty history");
        accepted.undo();
        check(!accepted.modified() && !accepted.can_undo() && accepted.can_redo() &&
                  encode_score(accepted.data()) == bytes,
              "identical accepted direction undo consumes exactly one history step");
        accepted.redo();
        check(accepted.modified() && encode_score(accepted.data()) == bytes,
              "identical accepted direction redo restores dirty revision");
        const auto other = temp.path / "other";
        std::filesystem::create_directory(other);
        {
            CurrentDirectory cwd(temp.path);
            const auto frozen_source = std::filesystem::absolute("with-sound.sxf");
            auto relative = ScoreDocument::open("with-sound.sxf");
            check(relative.path() == frozen_source, "relative open freezes absolute file identity");
            std::filesystem::current_path(other);
            relative.rename_layer(0, ascii("relative opened"));
            relative.save(temp.path / "relative-saved.sxf");
            check(ScoreDocument::open(temp.path / "relative-saved.sxf").data().sound_reference ==
                      extended.sound_reference,
                  "cwd change after open retains physical sound-reference folder");
            const auto identity = relative.path();
            rejects([&] { relative.save("foreign-folder.sxf"); },
                    "changed cwd cannot silently relocate relative sound save");
            check(relative.path() == identity && !relative.modified() &&
                      !std::filesystem::exists(other / "foreign-folder.sxf"),
                  "rejected relative relocation retains saved identity");
            std::filesystem::current_path(temp.path);
            ScoreDocument callback_doc(decode_score(bytes));
            const auto frozen_target = std::filesystem::absolute("callback-frozen.sxf");
            callback_doc.save("callback-frozen.sxf", [&] {
                std::filesystem::current_path(other);
                return false;
            });
            check(callback_doc.path() == frozen_target && read_file(frozen_target) == bytes &&
                      !std::filesystem::exists(other / "callback-frozen.sxf"),
                  "save callback cwd changes cannot redirect frozen destination");
        }
        const auto alias = temp.path / "same-physical-folder";
        std::filesystem::create_directory_symlink(temp.path, alias);
        auto alias_doc = ScoreDocument::open(sound_path);
        alias_doc.rename_layer(0, ascii("symlink save"));
        alias_doc.save(alias / "through-alias.sxf");
        check(ScoreDocument::open(temp.path / "through-alias.sxf").data().sound_reference == extended.sound_reference,
              "same physical parent via symlink allows sound-preserving save");
        std::filesystem::create_directory(other / "nested");
        const auto redirect = temp.path / "redirect";
        std::filesystem::create_directory_symlink(other / "nested", redirect);
#ifdef _WIN32
        // Win32 removes dot-dot before resolving a directory symlink. This
        // spelling therefore saves in the original physical Score folder.
        alias_doc.save(redirect / ".." / "escaped.sxf");
        check(!alias_doc.modified() && alias_doc.path() == std::filesystem::absolute(redirect / ".." / "escaped.sxf"),
              "Windows lexical parent save publishes clean path");
        check(ScoreDocument::open(temp.path / "escaped.sxf").data().sound_reference == extended.sound_reference &&
                  !std::filesystem::exists(other / "escaped.sxf"),
              "Windows dot-dot save preserves reference at actual filesystem destination");
#else
        const auto alias_identity = alias_doc.path();
        rejects([&] { alias_doc.save(redirect / ".." / "escaped.sxf"); },
                "symlink parent is resolved before dot-dot when comparing sound folder");
        check(alias_doc.path() == alias_identity && !alias_doc.modified() &&
                  !std::filesystem::exists(other / "escaped.sxf"),
              "physical-folder rejection preserves destination and saved state");
#endif
        auto replacement_data = decode_score(bytes);
        replacement_data.primary_layers[0].name = ascii("replacement");
        replacement_data.derived_layers[0].name = ascii("replacement");
        const auto replacement_bytes = encode_score(replacement_data);
        for (bool move : {false, true}) {
            auto replaced = ScoreDocument::open(fixture);
            ScoreDocument source(replacement_data);
            check(replaced.state_generation() == 0 && source.state_generation() == 0,
                  "replacement reproduction starts with equal zero counters");
            const auto target = temp.path / (move ? "move-replacement.sxf" : "copy-replacement.sxf");
            write_file_atomic(target, ascii("protected"));
            rejects(
                [&] {
                    replaced.save(target, [&] {
                        if (move)
                            replaced = ScoreDocument(replacement_data);
                        else
                            replaced = source;
                        return false;
                    });
                },
                "whole-document callback assignment rejects stale save");
            check(read_file(target) == ascii("protected") && encode_score(replaced.data()) == replacement_bytes &&
                      replaced.path().empty() && !replaced.modified() && !replaced.can_undo() &&
                      replaced.state_generation() == 1,
                  "stale save keeps replacement model identity and existing destination");
            check(replaced.set_exposure(ScoreBank::Primary, 0, 1, 1, ascii("7")),
                  "replacement document remains editable");
            replaced.undo();
            check(encode_score(replaced.data()) == replacement_bytes && !replaced.modified(),
                  "replacement document retains normal undo semantics");
        }
        auto assigned = ScoreDocument::open(fixture);
        assigned.set_exposure(ScoreBank::Primary, 0, 1, 1, ascii("8"));
        assigned.undo();
        const auto assigned_generation = assigned.state_generation();
        ScoreDocument source_history(replacement_data);
        source_history.set_exposure(ScoreBank::Derived, 0, 2, 1, ascii("9"));
        assigned = source_history;
        check(assigned.state_generation() == assigned_generation + 1 && assigned.modified() && assigned.can_undo(),
              "copy assignment keeps destination counter monotonic and clones content history");
        assigned.undo();
        check(encode_score(assigned.data()) == replacement_bytes && !assigned.modified(),
              "copied history remains independently undoable");
        const auto before_nested = encode_score(assigned.data());
        const auto nested_generation = assigned.state_generation();
        rejects(
            [&] { assigned.transact("nested assignment", [&](auto&) { assigned = ScoreDocument(replacement_data); }); },
            "whole-document assignment during transaction rejects");
        check(encode_score(assigned.data()) == before_nested && assigned.state_generation() == nested_generation,
              "rejected nested assignment preserves live transaction owner");
        auto donor = ScoreDocument::open(fixture);
        ScoreDocument receiver(replacement_data);
        const auto moved_target = temp.path / "move-source-save.sxf";
        write_file_atomic(moved_target, ascii("protected"));
        rejects(
            [&] {
                donor.save(moved_target, [&] {
                    receiver = std::move(donor);
                    return false;
                });
            },
            "moving a prepared-save source also invalidates its generation");
        check(read_file(moved_target) == ascii("protected") && encode_score(receiver.data()) == bytes,
              "move source save rejection preserves transferred document and destination");
        const auto native = decode_score(bytes);
        const auto plus = cel("", 2), minus = cel("", 4), blank = cel("", 8), hold = ScoreCell{};
        // These are independently supplied static-source oracles for native
        // 4FC140; they are not generated by the implementation under test.
        copy_oracle(native, {cel("10"), cel("20"), cel("30")}, {cel("10"), cel("11"), cel("12")});
        copy_oracle(native, {cel("3"), cel("2"), cel("1")}, {cel("3"), cel("2"), cel("1")});
        copy_oracle(native, {cel("10"), cel("20"), cel("10")}, {cel("10"), cel("11"), cel("10")});
        copy_oracle(native, {plus, plus, cel("1"), cel("2")}, {cel("2"), cel("3"), cel("4"), cel("1")});
        copy_oracle(native, {minus, minus, cel("1")}, {cel("3"), cel("2"), cel("1")});
        copy_oracle(native, {plus, minus, cel("10")}, {cel("12"), cel("11"), cel("10")});
        copy_oracle(native, {cel("1"), cel("200"), cel("100"), cel("300")}, {cel("2"), cel("3"), cel("1"), cel("3")});
        copy_oracle(native, {cel("1"), minus, minus, plus}, {cel("3"), cel("2"), cel("1"), cel("2")});
        copy_oracle(native, {cel("1"), minus, minus, cel("2")}, {cel("4"), cel("3"), cel("2"), cel("1")});
        copy_oracle(native, {cel("1"), plus, cel("2")}, {cel("1"), cel("2"), cel("3")});
        copy_oracle(native, {cel("1"), minus, blank, cel("100")}, {cel("2"), cel("1"), blank, cel("2")});
        copy_oracle(native, {blank, cel("1")}, {cel("99"), cel("1")}, {cel("99"), hold});
        copy_oracle(native, {blank, plus, cel("1")}, {blank_with_tail("ABCDEFGH"), cel("1"), cel("2")},
                    {cel("ABCDEFGH"), hold, hold});
        copy_oracle(native, {cel("1"), blank}, {cel("1"), blank_with_tail("ABCDEFGH")}, {hold, cel("ABCDEFGH")});
        copy_oracle(native, {cel("1"), hold, minus}, {cel("2"), cel("100"), cel("1")}, {hold, cel("99"), hold});
        copy_oracle(native, {cel("99999999"), plus}, {cel("99999999"), cel("10000000")});
        copy_oracle(native, {cel("3"), cel("", 6)}, {cel("3"), cel("4")});
        copy_oracle(native, {cel("X", 3), cel("1")}, {cel("1"), cel("2")});
        copy_oracle(native, {cel(" +12x"), cel("19")}, {cel("12"), cel("13")});
        const std::vector<ScoreCell> no_anchor_old{cel("91"), cel("92"), cel("93"), cel("ABCDEFGH", 16)};
        copy_oracle(native, {cel("0"), cel("-7"), cel("X"), blank}, no_anchor_old, no_anchor_old);
        copy_oracle(native, {cel("1"), cel("2")}, {cel("91"), cel("92")}, {cel("91"), cel("92")}, false);
        copy_oracle(native, {plus, plus, cel("10"), cel("9")}, {cel("8"), cel("9"), cel("10"), cel("9")});
        copy_oracle(native, {cel("99999999"), plus, cel("100")}, {cel("99999999"), cel("10000000"), cel("10000000")});
        copy_oracle(native, {cel("0x10"), cel("00000001")}, {hold, cel("1")});
        copy_oracle(native, {cel("7", 9), cel("2")}, {cel("7"), cel("6")});
        copy_oracle(native, {cel("1"), plus, cel("1")}, {cel("1"), cel("2"), cel("1")});
        auto copied = ScoreDocument::open(fixture);
        check(copied.copy_cel_numbers() && copied.data().primary_layers == native.primary_layers &&
                  copied.data().derived_layers[0].cells[0] == cel("1"),
              "actual native A1 copy changes Derived only");
        const auto copy_saved = temp.path / "native-copy.sxf";
        copied.save(copy_saved);
        check(ScoreDocument::open(copy_saved).data() == copied.data() && !copied.modified(),
              "native copy saves and reopens exact SXF state");
        copied.undo();
        check(copied.data() == native && copied.modified(), "saved cel-number copy undo restores original native bank");
        copied.redo();
        check(!copied.modified(), "saved cel-number copy redo reaches saved revision");
        // Simulate independently owned live metadata changes to isolate the
        // native cell-only history contract. This observer is test-only.
        auto& live = const_cast<ScoreData&>(copied.data());
        live.derived_layers[0].name = ascii("live name");
        live.derived_layers[0].field = 0;
        live.primary_layers[0].cells[1] = cel("88");
        live.general.fps = 12;
        live.direction = ascii("live direction");
        live.voice[0][0] = 42;
        const auto preserved_live = live;
        copied.undo();
        auto cell_only = preserved_live;
        for (std::size_t i = 0; i < cell_only.derived_layers.size(); ++i)
            cell_only.derived_layers[i].cells = native.derived_layers[i].cells;
        check(copied.data() == cell_only,
              "copy undo restores cells without resetting names field Primary General direction or voice");
        copied.redo();
        check(copied.data() == preserved_live, "copy redo retains all unrelated live state");
        ScoreDocument direction_only(native);
        direction_only.set_direction(ascii("recorded text"), 2);
        auto& direction_live = const_cast<ScoreData&>(direction_only.data());
        direction_live.derived_layers[0].field = 0;
        direction_live.primary_layers[0].cells[3] = cel("live");
        const auto other_live = direction_live;
        direction_only.undo();
        auto text_only = other_live;
        text_only.direction = native.direction;
        check(direction_only.data() == text_only,
              "direction undo is also string-only and leaves unrelated state current");
        direction_only.redo();
        check(direction_only.data() == other_live, "direction redo preserves unrelated live state");
        auto opaque_copy = extended;
        opaque_copy.derived_layers[0].field = 1;
        ScoreDocument opaque_copy_doc(opaque_copy);
        opaque_copy_doc.copy_cel_numbers();
        check(opaque_copy_doc.data().objects == opaque_copy.objects &&
                  opaque_copy_doc.data().sound_reference == opaque_copy.sound_reference &&
                  opaque_copy_doc.data().voice == opaque_copy.voice &&
                  opaque_copy_doc.data().primary_layers == opaque_copy.primary_layers,
              "copy preserves opaque objects relative audio voice and Primary");
        opaque_copy_doc.undo();
        check(encode_score(opaque_copy_doc.data()) == encode_score(opaque_copy),
              "opaque native copy undo restores exact bytes");
        ScoreDocument cancelled_copy(native);
        const auto cancelled_bytes = encode_score(cancelled_copy.data());
        unsigned cancellation_calls{};
        rejects([&] { cancelled_copy.copy_cel_numbers([&] { return ++cancellation_calls == 2; }); },
                "cancel after staged first row rejects copy");
        check(encode_score(cancelled_copy.data()) == cancelled_bytes && !cancelled_copy.modified() &&
                  !cancelled_copy.can_undo() && cancelled_copy.state_generation() == 0,
              "cancel publishes no cells history or dirty revision");
        {
            const auto before = cancelled_copy.data();
            const auto generation = cancelled_copy.state_generation();
            rejects(
                [&] {
                    cancelled_copy.copy_cel_numbers([&] {
                        cancelled_copy.set_cursor(1, 0);
                        return true;
                    });
                },
                "cursor cannot mutate live Score inside copy cancellation callback");
            check(cancelled_copy.data() == before && cancelled_copy.state_generation() == generation,
                  "rejected nested cursor leaves live Score unchanged");
            rejects([&] { cancelled_copy.transact("nested cursor", [&](auto&) { cancelled_copy.set_cursor(1, 0); }); },
                    "transaction callback cannot mutate live cursor");
            check(cancelled_copy.data() == before && cancelled_copy.state_generation() == generation,
                  "rejected transaction cursor preserves generation");
        }
        rejects([&] { cancelled_copy.copy_cel_numbers([&]() -> bool { throw std::bad_alloc(); }); },
                "copy preparation callback failure propagates");
        rejects(
            [&] {
                cancelled_copy.copy_cel_numbers([&] {
                    cancelled_copy = ScoreDocument(replacement_data);
                    return false;
                });
            },
            "reentrant document replacement during copy rejects");
        check(encode_score(cancelled_copy.data()) == cancelled_bytes && cancelled_copy.state_generation() == 0,
              "copy failures retain original model and generation");
        auto maximum_frames = native;
        maximum_frames.general.frame_count = 6000;
        for (auto* bank : {&maximum_frames.primary_layers, &maximum_frames.derived_layers})
            for (auto& layer : *bank)
                layer.cells.assign(6000, {});
        maximum_frames.voice.assign(6000, Bytes(maximum_frames.voice_stride));
        maximum_frames.primary_layers[0].cells.assign(6000, plus);
        maximum_frames.primary_layers[0].cells[0] = cel("99999999");
        ScoreDocument at_limit(maximum_frames);
        at_limit.copy_cel_numbers();
        check(at_limit.data().derived_layers[0].cells.back() == cel("10000599"),
              "maximum native frame count retains logical integer despite eight-byte decimal truncation");
        auto too_many = maximum_frames;
        too_many.general.frame_count = 6001;
        rejects([&] { ScoreDocument invalid(too_many); }, "over-limit Score count rejects before copy");
        auto disabled_copy = native;
        for (auto& layer : disabled_copy.derived_layers)
            layer.field = 0;
        ScoreDocument disabled_doc(disabled_copy);
        disabled_doc.set_direction({}, 0);
        disabled_doc.undo();
        check(disabled_doc.can_redo(), "disabled copy starts with an existing redo branch");
        disabled_doc.copy_cel_numbers();
        check(disabled_doc.data() == disabled_copy && disabled_doc.modified() && !disabled_doc.can_redo(),
              "byte-identical native copy still advances history dirty and truncates redo");
        disabled_doc.undo();
        check(!disabled_doc.modified() && !disabled_doc.can_undo(), "byte-identical copy is exactly one undo step");
        ScoreDocument copy_history(native);
        copy_history.copy_cel_numbers();
        ScoreDocument history_receiver(replacement_data);
        const auto receiver_generation = history_receiver.state_generation();
        history_receiver = copy_history;
        check(history_receiver.state_generation() == receiver_generation + 1 && history_receiver.modified(),
              "copy assignment retains selective rectangle history and advances destination generation");
        history_receiver.undo();
        check(history_receiver.data() == native && !history_receiver.modified(),
              "copied rectangle history undo remains valid");
        history_receiver.redo();
        ScoreDocument moved_history(std::move(history_receiver));
        moved_history.undo();
        check(moved_history.data() == native && !moved_history.modified(),
              "moved selective history retains native undo semantics");
        auto extended_copy = extended;
        extended_copy.derived_layers[0].cell_stride = 12;
        for (auto& cell : extended_copy.derived_layers[0].cells)
            cell.suffix = {0xa6, 0xa7};
        const auto extended_copy_path = temp.path / "opaque-copy.sxf";
        write_file_atomic(extended_copy_path, encode_score(extended_copy));
        auto saved_opaque = ScoreDocument::open(extended_copy_path);
        saved_opaque.copy_cel_numbers();
        saved_opaque.save(temp.path / "opaque-copy-saved.sxf");
        const auto saved_opaque_data = ScoreDocument::open(temp.path / "opaque-copy-saved.sxf").data();
        check(saved_opaque_data.sound_reference == extended_copy.sound_reference &&
                  saved_opaque_data.objects == extended_copy.objects &&
                  saved_opaque_data.derived_layers[0].cells[0].suffix == Bytes{0xa6, 0xa7},
              "actual native save reopen retains relative audio opaque objects and extended Derived stride");
        auto maximum_layers = native;
        maximum_layers.general.layer_count = 100;
        maximum_layers.primary_layers.resize(100, native.primary_layers[0]);
        maximum_layers.derived_layers.resize(100, native.derived_layers[0]);
        for (auto& layer : maximum_layers.derived_layers)
            layer.field = 0;
        maximum_layers.derived_layers.back().field = 1;
        ScoreDocument at_layer_limit(maximum_layers);
        at_layer_limit.copy_cel_numbers();
        check(at_layer_limit.data().derived_layers.back().cells[0] == cel("1") &&
                  at_layer_limit.data().derived_layers.front() == maximum_layers.derived_layers.front(),
              "maximum native layer count copies enabled final row only");
        maximum_layers.general.layer_count = 101;
        rejects([&] { ScoreDocument invalid(maximum_layers); }, "over-limit Score layer count rejects before copy");
        auto pathological = maximum_frames;
        for (std::size_t i = 0; i < 4; ++i) {
            pathological.primary_layers[i].cells.assign(6000, minus);
            pathological.primary_layers[i].cells[0] = cel("1");
        }
        ScoreDocument bounded_copy(pathological);
        const auto bounded_before = encode_score(bounded_copy.data());
        bounded_copy.copy_cel_numbers();
        if (bounded_copy.can_undo())
            bounded_copy.undo();
        check(encode_score(bounded_copy.data()) == bounded_before, "large prefix shift preserves undo fidelity");
        ScoreGeneral accepted_new;
        accepted_new.frame_count = 4;
        accepted_new.layer_count = 1;
        accepted_new.fps = 12;
        accepted_new.scene = {0, 0, 0, 7, 'J', 0, 0xcc, 0xdd};
        accepted_new.cut = {0, 0, 0, 9, 'X', 0, 0xaa, 0xbb};
        accepted_new.current_frame = 3;
        accepted_new.frame_display = 2;
        accepted_new.guide_line = 3;
        accepted_new.page = 24;
        accepted_new.settings = {99, 98, 97, 96, 95, 0xbeef};
        accepted_new.visibility = std::vector<std::int32_t>(7, 9);
        // Independent literal wire oracle from the native constructor/writer
        // contracts: 4 frames, one A row, metadata/raw tails as supplied.
        const auto new_literal = literal_hex("5742534301000007ff010000005400070000000400000001000c000000074a00"
                                             "ccdd000000095800aabb00000000000000000002000300180006000100040008"
                                             "00020010beef0000000100000001000000010000000000000001000000010000"
                                             "0001ff0200000006000000000000ff0300000037000000330001410000000100"
                                             "00000a0000000000000000000000000000000000000000000000000000000000"
                                             "0000000000000000000000ff040000003700000033000141000000010000000a"
                                             "0000000000000000000000000000000000000000000000000000000000000000"
                                             "0000000000000000ff050000001c000000060000000000000000000000000000"
                                             "00000000000000000000ff06000000020000ff07000000080000000000000000");
        auto created = ScoreDocument::create(accepted_new);
        check(new_literal.size() == 288 && encode_score(created.data()) == new_literal,
              "native NEW matches complete literal 288-byte SXF including raw suffix tails");
        check(created.path().empty() && !created.modified() && !created.can_undo() && !created.can_redo() &&
                  created.state_generation() == 0,
              "NEW publishes clean empty path and history");
        const auto new_path = temp.path / "created.sxf";
        created.save(new_path);
        const auto reopened_new = ScoreDocument::open(new_path);
        check(read_file(new_path) == new_literal && reopened_new.data() == created.data() && !reopened_new.modified(),
              "actual NEW native save and reopen");
        auto explicit_sixth = accepted_new;
        explicit_sixth.settings[5] = 0xcafe;
        auto different_sixth = ScoreDocument::create(explicit_sixth);
        check(different_sixth.data().general.settings == std::vector<std::uint16_t>{1, 4, 8, 2, 16, 0xcafe},
              "NEW retains caller-supplied unproven sixth setting");
        explicit_sixth.current_frame = -7;
        explicit_sixth.current_layer = 900;
        auto reset_cursor = ScoreDocument::create(explicit_sixth);
        check(reset_cursor.data().general.current_frame == 0 && reset_cursor.data().general.current_layer == 0,
              "NEW resets cursors before packet geometry validation");
        auto name_general = accepted_new;
        name_general.layer_count = 100;
        auto named = ScoreDocument::create(name_general);
        check(named.data().primary_layers[0].name == ascii("A") && named.data().primary_layers[25].name == ascii("Z") &&
                  named.data().primary_layers[26].name == ascii("AA") &&
                  named.data().primary_layers[51].name == ascii("AZ") &&
                  named.data().primary_layers[52].name == ascii("BA") &&
                  named.data().primary_layers[99].name == ascii("CV"),
              "NEW native naming boundaries through 100 layers");
        check(named.data().primary_layers == named.data().derived_layers,
              "NEW creates equal paired names fields and zero cell arrays");
        auto bg = ScoreDocument::create(name_general, true);
        check(bg.data().general.layer_count == 100 && bg.data().primary_layers.size() == 100 &&
                  bg.data().primary_layers.front().name == ascii("-BG") &&
                  bg.data().primary_layers[1].name == ascii("A") && bg.data().primary_layers.back().name == ascii("CU"),
              "background occupies one accepted total-layer slot");
        auto only_bg = ScoreDocument::create(accepted_new, true);
        check(only_bg.data().primary_layers.front().name == ascii("-BG") && only_bg.data().primary_layers.size() == 1,
              "one-layer background NEW contains only BG");
        auto six_bg_general = accepted_new;
        six_bg_general.layer_count = 6;
        auto six_bg = ScoreDocument::create(six_bg_general, true);
        check(six_bg.data().primary_layers[5].name == ascii("E") &&
                  six_bg.data().primary_layers == six_bg.data().derived_layers,
              "six-layer background NEW ends at E in both banks");
        {
            auto spec = accepted_new;
            spec.frame_count = 12;
            spec.layer_count = 2;
            auto d = ScoreDocument::create(spec);
            d.set_exposure(ScoreBank::Derived, 1, 1, 1, ascii("held"));
            d.auto_input(ScoreBank::Derived, 1, 0, 10, 0, 3, 1, 2, 0);
            for (const auto& row : d.data().derived_layers) {
                for (int i = 0; i < 11; ++i)
                    check(row.cells[i].marker == (i % 2 == 0) && (i % 2 || row.cells[i].label[0] == '3' - (i / 2) % 3),
                          "descending auto-input cycles per layer at requested spacing");
            }
            check(d.data().derived_layers[1].cells[1].label[0] == 'h' && !d.data().primary_layers[0].cells[0].marker,
                  "auto-input preserves latent labels and other bank");
            d.set_cursor(8, 1);
            d.undo();
            check(d.data().derived_layers[1].cells[1].marker == 1 && d.data().general.current_frame == 8,
                  "auto-input undo restores selection rectangle without moving live cursor");
            d.redo();
            d.auto_input(ScoreBank::Primary, 0, 0, 0, 11, 2, 2, 1, 0);
            check(d.data().primary_layers[0].cells[0].label[0] == '2' &&
                      d.data().primary_layers[0].cells[1].marker == 0,
                  "equal endpoints emit one anchor");
        }
        {
            auto d = ScoreDocument::create(accepted_new);
            ScorePencilObject stroke;
            stroke.stroke_width = 2;
            stroke.color = 0xff;
            stroke.mode = 1;
            stroke.points = {{0, 0}, {1, 0}, {2, 0}, {4, 0}, {6, 0}, {8, 0}, {10, 0}};
            check(d.add_pencil(stroke) && d.typed_objects().pencils.front().points.size() == 6,
                  "pen discards sub-two-unit points");
            const ScorePencilPoint center{4, 0};
            check(!d.erase_pencil(2, std::span(&center, 1), 1, 1), "eraser skips the other bank");
            check(d.erase_pencil(1, std::span(&center, 1), 1, 1) && d.typed_objects().pencils.size() == 2,
                  "point erasure splits and appends the surviving tail");
            const auto split = d.typed_objects();
            d.undo();
            check(d.typed_objects().pencils.size() == 1 && d.typed_objects().pencils[0].points[2] == center,
                  "one undo restores unsplit pencil");
            d.redo();
            d.save(temp.path / "pencil.sxf");
            check(ScoreDocument::open(temp.path / "pencil.sxf").typed_objects() == split,
                  "split Pencil geometry and ink survive SXF reopening");
        }
        auto frame_new = accepted_new;
        frame_new.frame_count = 6000;
        auto largest_frames = ScoreDocument::create(frame_new);
        check(largest_frames.data().primary_layers[0].cells.size() == 6000 &&
                  largest_frames.data().voice.size() == 6000 && largest_frames.data().voice.back() == Bytes(6),
              "NEW accepts native maximum frame count with zero voice records");
        for (int invalid : {-1, 0, 3, 6001}) {
            auto rejected = accepted_new;
            rejected.frame_count = invalid;
            rejects([&] { ScoreDocument::create(rejected); }, "invalid NEW frame count rejects");
        }
        for (int invalid : {-1, 0, 101}) {
            auto rejected = accepted_new;
            rejected.layer_count = invalid;
            rejects([&] { ScoreDocument::create(rejected); }, "invalid NEW layer count rejects");
        }
        auto rejected_new = accepted_new;
        rejected_new.fps = 0;
        rejects([&] { ScoreDocument::create(rejected_new); }, "NEW zero fps rejects");
        for (unsigned count : {0, 5, 7}) {
            rejected_new = accepted_new;
            rejected_new.settings.resize(count);
            rejects([&] { ScoreDocument::create(rejected_new); }, "NEW requires exact explicit six-setting packet");
        }
        for (unsigned count : {0, 6, 8}) {
            rejected_new = accepted_new;
            rejected_new.visibility.resize(count);
            rejects([&] { ScoreDocument::create(rejected_new); }, "NEW requires exact seven visibility slots");
        }
        rejected_new = accepted_new;
        rejected_new.suffix = {0xaa};
        rejects([&] { ScoreDocument::create(rejected_new); }, "NEW rejects unknown General extension");
        check(encode_score(created.data()) == new_literal && !created.modified(),
              "failed independent NEW construction leaves existing document unchanged");
        ScoreDocument general_doc(native);
        auto accepted_general = native.general;
        accepted_general.fps = 30;
        accepted_general.scene = {0, 0, 0, 23, 'A', 0, 'X', 0xff};
        accepted_general.cut = {0, 0, 0, 42, 0xfe, 0, 0xcd, 0xab};
        accepted_general.frame_display = 2;
        accepted_general.guide_line = 7;
        accepted_general.page = 48;
        accepted_general.current_frame = 23;
        accepted_general.current_layer = 5;
        auto general_expected = native;
        general_expected.general = accepted_general;
        check(general_doc.set_general(accepted_general) && general_doc.modified() &&
                  general_doc.data() == general_expected,
              "same-dimension accepted General copies all base fields and raw numbers");
        general_doc.set_lane_visible(ScoreLane::KeyAnimation, false);
        general_expected.general.visibility[0] = 0;
        general_doc.undo();
        auto general_undo = native;
        general_undo.general.current_frame = 23;
        general_undo.general.current_layer = 5;
        general_undo.general.visibility[0] = 0;
        check(general_doc.data() == general_undo && !general_doc.modified() && !general_doc.can_undo(),
              "General undo restores six metadata fields but retains cursors and visibility");
        general_doc.redo();
        check(general_doc.data() == general_expected && general_doc.modified(),
              "General redo restores complete raw metadata and preserves current cursors");
        const auto general_path = temp.path / "general.sxf";
        general_doc.save(general_path);
        check(ScoreDocument::open(general_path).data() == general_expected && !general_doc.modified(),
              "actual accepted General native save and reopen");
        general_doc.undo();
        check(general_doc.modified() && general_doc.data() == general_undo,
              "General undo after save restores prior metadata with current cursor");
        general_doc.redo();
        check(!general_doc.modified(), "General redo reaches saved metadata revision");
        ScoreDocument identical_general(native);
        check(identical_general.set_general(native.general) && identical_general.modified() &&
                  identical_general.can_undo(),
              "identical accepted General still records dirty history");
        identical_general.undo();
        check(identical_general.data() == native && !identical_general.modified() && !identical_general.can_undo(),
              "identical General is exactly one undo step");
        identical_general.set_general(native.general);
        check(!identical_general.can_redo(), "identical General acceptance truncates old redo");
        ScoreDocument cursor_general(native);
        auto cursors = native.general;
        cursors.current_frame = 3;
        cursors.current_layer = 2;
        cursor_general.set_general(cursors);
        cursor_general.undo();
        auto cursor_expected = native;
        cursor_expected.general = cursors;
        check(cursor_general.data() == cursor_expected && !cursor_general.modified(),
              "cursor-only General acceptance undo leaves accepted cursors current");
        cursor_general.redo();
        check(cursor_general.data() == cursor_expected && cursor_general.modified(),
              "cursor-only General redo advances revision without replaying cursors");
        const auto invalid_baseline = encode_score(general_doc.data());
        const auto invalid_generation = general_doc.state_generation();
        auto invalid_general = general_doc.data().general;
        invalid_general.frame_count = 6001;
        rejects([&] { general_doc.set_general(invalid_general); }, "General over-limit frame count rejects");
        invalid_general = general_doc.data().general;
        invalid_general.layer_count = 101;
        rejects([&] { general_doc.set_general(invalid_general); }, "General over-limit layer count rejects");
        invalid_general = general_doc.data().general;
        invalid_general.settings[5] ^= 1;
        rejects([&] { general_doc.set_general(invalid_general); }, "General session setting change rejects");
        invalid_general = general_doc.data().general;
        invalid_general.visibility[0] ^= 1;
        rejects([&] { general_doc.set_general(invalid_general); }, "General visibility change rejects");
        invalid_general = general_doc.data().general;
        invalid_general.suffix = {0xbb};
        rejects([&] { general_doc.set_general(invalid_general); }, "General unknown extension change rejects");
        invalid_general = general_doc.data().general;
        invalid_general.current_frame = 24;
        rejects([&] { general_doc.set_general(invalid_general); }, "General out-of-range frame cursor rejects");
        invalid_general = general_doc.data().general;
        invalid_general.current_layer = -1;
        rejects([&] { general_doc.set_general(invalid_general); }, "General negative layer cursor rejects");
        invalid_general = general_doc.data().general;
        invalid_general.fps = 0;
        rejects([&] { general_doc.set_general(invalid_general); }, "General invalid fps rejects");
        check(encode_score(general_doc.data()) == invalid_baseline &&
                  general_doc.state_generation() == invalid_generation &&
                  general_doc.path() == std::filesystem::absolute(general_path) && !general_doc.modified(),
              "rejected General packets preserve model generation path and saved revision");
        ScoreDocument opaque_general(extended_copy);
        auto opaque_metadata = opaque_general.data().general;
        opaque_metadata.fps = 60;
        opaque_general.set_general(opaque_metadata);
        check(opaque_general.data().objects == extended_copy.objects &&
                  opaque_general.data().sound_reference == extended_copy.sound_reference &&
                  opaque_general.data().general.suffix == extended_copy.general.suffix &&
                  opaque_general.data().primary_layers == extended_copy.primary_layers &&
                  opaque_general.data().voice == extended_copy.voice,
              "General metadata edits preserve opaque object audio extensions and cells");
        opaque_general.undo();
        check(encode_score(opaque_general.data()) == encode_score(extended_copy),
              "General metadata undo restores exact extended Score bytes");
        ScoreDocument selective_metadata(native);
        selective_metadata.set_general(accepted_general);
        auto& metadata_live = const_cast<ScoreData&>(selective_metadata.data());
        metadata_live.general.settings[5] = 0xcafe;
        metadata_live.general.current_frame = 1;
        metadata_live.general.current_layer = 1;
        metadata_live.general.suffix = {0xcd};
        metadata_live.direction = ascii("live metadata");
        metadata_live.derived_layers[0].name = ascii("live row");
        const auto live_metadata = metadata_live;
        selective_metadata.undo();
        auto selective_expected = live_metadata;
        selective_expected.general.fps = native.general.fps;
        selective_expected.general.scene = native.general.scene;
        selective_expected.general.cut = native.general.cut;
        selective_expected.general.frame_display = native.general.frame_display;
        selective_expected.general.guide_line = native.general.guide_line;
        selective_expected.general.page = native.general.page;
        check(selective_metadata.data() == selective_expected,
              "General history does not restore unrelated live settings suffix cursor text or layer names");
        selective_metadata.redo();
        check(selective_metadata.data() == live_metadata, "General redo preserves unrelated live owners");
        ScoreDocument assigned_metadata(native);
        assigned_metadata = general_doc;
        assigned_metadata.undo();
        check(assigned_metadata.data() == general_undo && assigned_metadata.modified(),
              "General selective payload remains valid after copy assignment");
        ScoreDocument moved_metadata(std::move(assigned_metadata));
        moved_metadata.redo();
        check(moved_metadata.data() == general_expected && !moved_metadata.modified(),
              "General payload remains valid after move and redo");
        auto three_general = accepted_new;
        three_general.layer_count = 3;
        auto three = ScoreDocument::create(three_general).data();
        three.general.current_layer = 2;
        three.general.current_frame = 3;
        ScoreLayer new_row;
        new_row.name = ascii("X");
        new_row.cells.resize(4);
        const auto row_literal = literal_hex(
            "000158000000010000000a00000000000000000000000000000000000000000000000000000000000000000000000000000000");
        check(row_literal.size() == 51, "independent X row literal is native minimum 51 bytes");
        ScoreDocument row_insert(three);
        check(row_insert.insert_layer(0, ascii("X")) && row_insert.modified() && row_insert.can_undo(),
              "paired insert accepts one dirty history step");
        auto inserted_expected = three;
        inserted_expected.primary_layers.insert(inserted_expected.primary_layers.begin(), new_row);
        inserted_expected.derived_layers.insert(inserted_expected.derived_layers.begin(), new_row);
        ++inserted_expected.general.layer_count;
        check(row_insert.data() == inserted_expected && row_insert.data().general.current_layer == 2 &&
                  row_insert.data().general.current_frame == 3,
              "front insert preserves numeric cursors and old rows exactly");
        const auto inserted_bytes = encode_score(row_insert.data());
        Reader inserted_wire(inserted_bytes);
        inserted_wire.take(8);
        inserted_wire.u16();
        inserted_wire.section();
        inserted_wire.u16();
        inserted_wire.section();
        inserted_wire.u16();
        auto layer_wire = inserted_wire.section();
        auto inserted_row_wire = layer_wire.section();
        check(inserted_row_wire.rest() == row_literal,
              "inserted row uses literal native field1 stride10 and four zero cells");
        row_insert.undo();
        check(row_insert.data() == three && !row_insert.modified() && !row_insert.can_undo(),
              "insert undo detaches pair without restoring prior cursor snapshot");
        row_insert.redo();
        check(row_insert.data() == inserted_expected && row_insert.modified(), "insert redo reattaches same pair");
        const auto row_path = temp.path / "inserted-row.sxf";
        row_insert.save(row_path);
        check(ScoreDocument::open(row_path).data() == inserted_expected && !row_insert.modified(),
              "paired insertion actually saves and reopens native SXF");
        row_insert.undo();
        check(row_insert.data() == three && row_insert.modified(),
              "insert undo after save restores old topology and dirties");
        row_insert.redo();
        check(!row_insert.modified(), "insert redo reaches saved topology revision");
        for (std::int32_t gap : {-1, 1, 3}) {
            ScoreDocument gap_doc(three);
            check(gap_doc.insert_layer(gap, ascii("X")), "middle or append insertion accepts");
            const auto slot = gap == -1 ? 3U : std::size_t(gap);
            check(gap_doc.data().primary_layers[slot] == new_row && gap_doc.data().derived_layers[slot] == new_row &&
                      gap_doc.data().general.current_layer == 2,
                  "resolved insertion slot applies to both banks without cursor adjustment");
            gap_doc.undo();
            check(gap_doc.data() == three, "resolved gap undo restores old rows");
        }
        ScoreDocument row_delete(three);
        check(row_delete.delete_layer(2) && row_delete.data().general.current_layer == 1 &&
                  row_delete.data().general.current_frame == 3,
              "last-row delete clamps layer cursor only");
        auto deleted_expected = three;
        deleted_expected.primary_layers.pop_back();
        deleted_expected.derived_layers.pop_back();
        --deleted_expected.general.layer_count;
        deleted_expected.general.current_layer = 1;
        check(row_delete.data() == deleted_expected && row_delete.modified(), "delete removes whole paired row");
        row_delete.undo();
        auto deleted_undo = three;
        deleted_undo.general.current_layer = 1;
        check(row_delete.data() == deleted_undo && !row_delete.modified(),
              "delete undo attaches old pair but leaves clamped layer cursor current");
        row_delete.redo();
        check(row_delete.data() == deleted_expected, "delete redo detaches old pair again");
        const auto delete_path = temp.path / "deleted-row.sxf";
        row_delete.save(delete_path);
        check(ScoreDocument::open(delete_path).data() == deleted_expected,
              "paired deletion actually saves and reopens native SXF");
        ScoreDocument middle_delete(three);
        middle_delete.delete_layer(0);
        check(middle_delete.data().primary_layers[0].name == ascii("B") &&
                  middle_delete.data().derived_layers[0].name == ascii("B") &&
                  middle_delete.data().general.current_layer == 1,
              "front deletion shifts both banks and applies only native upper clamp");
        ScoreDocument stable_cursor(three);
        stable_cursor.insert_layer(0, ascii("X"));
        auto after_insert_general = stable_cursor.data().general;
        after_insert_general.current_layer = 2;
        stable_cursor.set_general(after_insert_general);
        stable_cursor.undo();
        stable_cursor.undo();
        check(stable_cursor.data() == three && stable_cursor.data().general.current_layer == 2,
              "Undo General then inserted layer keeps accepted cursor current");
        ScoreDocument live_pair(three);
        live_pair.insert_layer(0, ascii("X"));
        auto& inserted_live = const_cast<ScoreData&>(live_pair.data());
        inserted_live.primary_layers[0].name = ascii("current primary");
        inserted_live.primary_layers[0].field = 7;
        inserted_live.primary_layers[0].cells[2] = cel("41");
        inserted_live.primary_layers[0].suffix = {0xbc};
        inserted_live.derived_layers[0].name = ascii("current derived");
        inserted_live.derived_layers[0].field = 0;
        inserted_live.derived_layers[0].cells[1] = cel("42");
        inserted_live.derived_layers[0].suffix = {0xbd};
        inserted_live.direction = ascii("live row metadata");
        inserted_live.general.fps = 60;
        const auto actual_primary = inserted_live.primary_layers[0], actual_derived = inserted_live.derived_layers[0];
        live_pair.undo();
        const auto detached_live = live_pair.data();
        check(detached_live.direction == ascii("live row metadata") && detached_live.general.fps == 60,
              "layer detach history leaves unrelated live state current");
        live_pair.redo();
        check(live_pair.data().primary_layers[0] == actual_primary &&
                  live_pair.data().derived_layers[0] == actual_derived &&
                  live_pair.data().direction == detached_live.direction,
              "insert redo reattaches actual modified pair captured by undo");
        ScoreDocument live_deleted(three);
        live_deleted.delete_layer(1);
        live_deleted.undo();
        auto& reattached_live = const_cast<ScoreData&>(live_deleted.data());
        reattached_live.primary_layers[1].name = ascii("edited after attach");
        reattached_live.derived_layers[1].cells[3] = cel("77");
        const auto edited_primary = reattached_live.primary_layers[1],
                   edited_derived = reattached_live.derived_layers[1];
        live_deleted.redo();
        live_deleted.undo();
        check(live_deleted.data().primary_layers[1] == edited_primary &&
                  live_deleted.data().derived_layers[1] == edited_derived,
              "delete undo after redo uses actual pair detached by redo");
        auto transported = extended_copy;
        // Noncanonical 14-byte cell tails are a rebuild retention policy;
        // native reader skips them and its writer emits ten-byte records.
        transported.primary_layers[1].cell_stride = 14;
        transported.derived_layers[1].cell_stride = 14;
        for (auto* layer : {&transported.primary_layers[1], &transported.derived_layers[1]}) {
            for (auto& cell : layer->cells)
                cell.suffix = {0x11, 0x22, 0x33, 0x44};
            layer->suffix = {0xdd, 0xee};
        }
        transported.primary_suffix = {0xa8};
        transported.derived_suffix = {0xa9};
        transported.direction_suffix = {0xaa};
        transported.voice_suffix = {0xab};
        const auto transported_path = temp.path / "transported-rows.sxf";
        write_file_atomic(transported_path, encode_score(transported));
        auto transported_doc = ScoreDocument::open(transported_path);
        transported_doc.insert_layer(1, ascii("X"));
        auto transported_expected = transported;
        ScoreLayer transported_new;
        transported_new.name = ascii("X");
        transported_new.cells.resize(transported.general.frame_count);
        transported_expected.primary_layers.insert(transported_expected.primary_layers.begin() + 1, transported_new);
        transported_expected.derived_layers.insert(transported_expected.derived_layers.begin() + 1, transported_new);
        ++transported_expected.general.layer_count;
        check(transported_doc.data() == transported_expected &&
                  transported_doc.data().primary_layers[1].cell_stride == 10,
              "insert retains existing extended rows and opaque sections but new row uses native ten-byte stride");
        transported_doc.save(temp.path / "transported-insert.sxf");
        check(ScoreDocument::open(temp.path / "transported-insert.sxf").data() == transported_expected,
              "insert save reopen preserves audio objects bank tails and extended old cells");
        transported_doc.undo();
        check(encode_score(transported_doc.data()) == encode_score(transported),
              "insert undo returns exact original extended file bytes");
        transported_doc.delete_layer(1);
        transported_doc.undo();
        check(encode_score(transported_doc.data()) == encode_score(transported),
              "deleted extended pair undo preserves every raw tail");
        ScoreDocument invalid_rows(three);
        const auto invalid_rows_bytes = encode_score(invalid_rows.data());
        for (std::int32_t index : {-2, 4, std::numeric_limits<std::int32_t>::max()})
            rejects([&] { invalid_rows.insert_layer(index, ascii("X")); }, "invalid insert gap rejects");
        rejects([&] { invalid_rows.insert_layer(0, Bytes{'A', 0, 'B'}); }, "insert rejects embedded NUL name");
        rejects([&] { invalid_rows.insert_layer(0, Bytes(65536, 'A')); }, "insert rejects over-limit native name");
        rejects([&] { invalid_rows.delete_layer(3); }, "delete rejects index equal to count");
        rejects([&] { invalid_rows.delete_layer(std::numeric_limits<std::size_t>::max()); },
                "delete rejects index overflow");
        rejects(
            [&] { invalid_rows.transact("nested insert", [&](auto&) { invalid_rows.insert_layer(0, ascii("X")); }); },
            "reentrant row insertion rejects live mutation");
        rejects([&] { invalid_rows.transact("nested delete", [&](auto&) { invalid_rows.delete_layer(0); }); },
                "reentrant row deletion rejects live mutation");
        check(encode_score(invalid_rows.data()) == invalid_rows_bytes && invalid_rows.state_generation() == 0 &&
                  !invalid_rows.modified() && !invalid_rows.can_undo(),
              "failed row commands publish no model history or dirty state");
        ScoreDocument cap_insert(named.data());
        cap_insert.set_general(cap_insert.data().general);
        cap_insert.undo();
        const auto cap_generation = cap_insert.state_generation();
        const auto cap_bytes = encode_score(cap_insert.data());
        check(!cap_insert.insert_layer(-1, ascii("X")) && cap_insert.state_generation() == cap_generation &&
                  encode_score(cap_insert.data()) == cap_bytes && !cap_insert.modified() && cap_insert.can_redo(),
              "100-layer insertion gate preserves generation saved state and redo");
        ScoreDocument cap_delete(ScoreDocument::create(accepted_new));
        cap_delete.set_general(cap_delete.data().general);
        cap_delete.undo();
        const auto delete_generation = cap_delete.state_generation();
        const auto single_bytes = encode_score(cap_delete.data());
        check(!cap_delete.delete_layer(0) && cap_delete.state_generation() == delete_generation &&
                  encode_score(cap_delete.data()) == single_bytes && !cap_delete.modified() && cap_delete.can_redo(),
              "single-layer deletion gate preserves generation saved state and redo");
        ScoreDocument redo_rows(three);
        redo_rows.insert_layer(0, ascii("X"));
        redo_rows.undo();
        redo_rows.delete_layer(0);
        check(!redo_rows.can_redo() && redo_rows.modified(), "successful row command truncates previous redo");
        ScoreDocument duplicate_rows(three);
        check(duplicate_rows.insert_layer(-1, ascii("A")) &&
                  duplicate_rows.data().primary_layers.back().name == ascii("A"),
              "native raw row names may duplicate existing names");
        ScoreDocument raw_rows(three);
        check(raw_rows.insert_layer(-1, Bytes{0x81, 0x40}) &&
                  raw_rows.data().derived_layers.back().name == Bytes{0x81, 0x40},
              "insert keeps encoded native name bytes without UTF-8 reinterpretation");
        ScoreDocument empty_name(three);
        check(empty_name.insert_layer(0, {}) && empty_name.data().primary_layers[0].name.empty(),
              "primitive insert accepts empty native row name");
        ScoreDocument assigned_rows(three);
        assigned_rows = row_insert;
        assigned_rows.undo();
        check(assigned_rows.data() == three && assigned_rows.modified(),
              "insert selective history retains valid undo after copy assignment");
        ScoreDocument moved_rows(std::move(assigned_rows));
        moved_rows.redo();
        check(moved_rows.data() == inserted_expected && !moved_rows.modified(),
              "insert selective history retains valid redo after move");
        ScoreDocument assigned_deleted(three);
        assigned_deleted = row_delete;
        assigned_deleted.undo();
        check(assigned_deleted.data() == deleted_undo && assigned_deleted.modified(),
              "detached pair payload survives copied delete history");
        ScoreDocument moved_deleted(std::move(assigned_deleted));
        moved_deleted.redo();
        check(moved_deleted.data() == deleted_expected && !moved_deleted.modified(),
              "detached pair payload survives moved delete history");
        auto frame_general = accepted_new;
        frame_general.frame_count = 6;
        frame_general.layer_count = 2;
        auto frames = ScoreDocument::create(frame_general).data();
        frames.general.current_frame = 5;
        frames.general.current_layer = 1;
        for (std::size_t row = 0; row < 2; ++row)
            for (std::size_t frame = 0; frame < 6; ++frame) {
                frames.primary_layers[row].cells[frame] = cel(std::to_string(1 + frame + row * 10));
                frames.derived_layers[row].cells[frame] = cel(std::to_string(101 + frame + row * 10));
            }
        frames.voice = {Bytes{1, 2, 3, 4, 5, 6},       Bytes{11, 12, 13, 14, 15, 16}, Bytes{21, 22, 23, 24, 25, 26},
                        Bytes{31, 32, 33, 34, 35, 36}, Bytes{41, 42, 43, 44, 45, 46}, Bytes{51, 52, 53, 54, 55, 56}};
        ScoreDocument frame_insert(frames);
        check(frame_insert.insert_frames(1, 2) && frame_insert.modified() && frame_insert.can_undo(),
              "frame insertion publishes one dirty command");
        auto frame_inserted = frames;
        frame_inserted.general.frame_count = 8;
        frame_inserted.primary_layers[0].cells = {cel("1"), {}, {}, cel("2"), cel("3"), cel("4"), cel("5"), cel("6")};
        frame_inserted.primary_layers[1].cells = {cel("11"), {},        {},        cel("12"),
                                                  cel("13"), cel("14"), cel("15"), cel("16")};
        frame_inserted.derived_layers[0].cells = {cel("101"), {},         {},         cel("102"),
                                                  cel("103"), cel("104"), cel("105"), cel("106")};
        frame_inserted.derived_layers[1].cells = {cel("111"), {},         {},         cel("112"),
                                                  cel("113"), cel("114"), cel("115"), cel("116")};
        frame_inserted.voice = {frames.voice[0], Bytes(6),        Bytes(6),        frames.voice[1],
                                frames.voice[2], frames.voice[3], frames.voice[4], frames.voice[5]};
        check(frame_insert.data() == frame_inserted,
              "literal middle insertion shifts both cell banks and voice while retaining numeric cursors");
        frame_insert.undo();
        check(frame_insert.data() == frames && !frame_insert.modified() && !frame_insert.can_undo(),
              "insert undo deletes fixed actual range");
        frame_insert.redo();
        check(frame_insert.data() == frame_inserted && frame_insert.modified(),
              "insert redo creates native zero marker labels and voice");
        const auto frame_insert_path = temp.path / "inserted-frames.sxf";
        frame_insert.save(frame_insert_path);
        check(ScoreDocument::open(frame_insert_path).data() == frame_inserted && !frame_insert.modified(),
              "actual inserted frames native save and reopen");
        frame_insert.undo();
        check(frame_insert.modified() && frame_insert.data() == frames, "insert undo after save dirties revision");
        frame_insert.redo();
        check(!frame_insert.modified(), "insert redo reaches saved revision");
        for (std::int32_t gap : {-1, 0, 6}) {
            ScoreDocument gap_frames(frames);
            check(gap_frames.insert_frames(gap, 1), "front or append frame insertion accepts");
            const auto slot = gap == -1 ? 6U : std::size_t(gap);
            check(gap_frames.data().primary_layers[0].cells[slot] == ScoreCell{} &&
                      gap_frames.data().derived_layers[1].cells[slot] == ScoreCell{} &&
                      gap_frames.data().voice[slot] == Bytes(6) && gap_frames.data().general.current_frame == 5 &&
                      gap_frames.data().general.current_layer == 1,
                  "resolved frame gap and cursor contract");
            gap_frames.undo();
            check(gap_frames.data() == frames, "frame gap undo preserves original order");
        }
        ScoreDocument transient_frames(frames);
        transient_frames.insert_frames(1, 2);
        auto& transient_live = const_cast<ScoreData&>(transient_frames.data());
        transient_live.primary_layers[0].cells[1] = cel("88");
        transient_live.derived_layers[1].cells[2] = cel("99");
        transient_live.voice[1] = Bytes{9, 8, 7, 6, 5, 4};
        transient_live.direction = ascii("current direction");
        transient_live.primary_layers[0].name = ascii("current name");
        transient_live.general.fps = 60;
        transient_frames.undo();
        transient_frames.redo();
        auto transient_expected = frame_inserted;
        transient_expected.direction = ascii("current direction");
        transient_expected.primary_layers[0].name = ascii("current name");
        transient_expected.general.fps = 60;
        check(transient_frames.data() == transient_expected,
              "insert redo never retains edited inserted cells or voice and preserves unrelated live owners");
        auto early_cursor = frames;
        early_cursor.general.current_frame = 1;
        ScoreDocument frame_cursor_history(early_cursor);
        frame_cursor_history.insert_frames(5, 2);
        auto frame_cursor_packet = frame_cursor_history.data().general;
        frame_cursor_packet.current_frame = 7;
        frame_cursor_history.set_general(frame_cursor_packet);
        frame_cursor_history.undo();
        frame_cursor_history.undo();
        check(frame_cursor_history.data().general.frame_count == 6 &&
                  frame_cursor_history.data().general.current_frame == 5 &&
                  frame_cursor_history.data().primary_layers == early_cursor.primary_layers,
              "Undo General then inserted frames clamps the currently accepted cursor on removal");
        frame_cursor_history.redo();
        check(frame_cursor_history.data().general.frame_count == 8 &&
                  frame_cursor_history.data().general.current_frame == 5,
              "insert redo leaves clamped cursor instead of restoring accepted seven");
        ScoreDocument frame_delete(frame_inserted);
        auto delete_cursor = frame_delete.data().general;
        delete_cursor.current_frame = 7;
        frame_delete.set_general(delete_cursor);
        check(frame_delete.delete_frames(6, 3) && frame_delete.data().general.frame_count == 6 &&
                  frame_delete.data().general.current_frame == 5,
              "tail availability caps deletion and upper-clamps frame cursor");
        auto frame_deleted = frame_inserted;
        frame_deleted.general.frame_count = 6;
        for (auto* rows : {&frame_deleted.primary_layers, &frame_deleted.derived_layers})
            for (auto& row : *rows)
                row.cells.resize(6);
        frame_deleted.voice.resize(6);
        check(frame_delete.data() == frame_deleted,
              "literal tail deletion preserves all earlier records and layer cursor");
        frame_delete.undo();
        auto frame_restored = frame_inserted;
        check(frame_delete.data() == frame_restored,
              "deleted tail undo restores original cells voice and order but retains clamped cursor");
        frame_delete.redo();
        check(frame_delete.data() == frame_deleted, "deleted tail redo uses fixed actual count");
        ScoreDocument deleted_cursor_history(frame_inserted);
        auto delete_cursor_packet = deleted_cursor_history.data().general;
        delete_cursor_packet.current_frame = 7;
        deleted_cursor_history.set_general(delete_cursor_packet);
        deleted_cursor_history.delete_frames(6, 2);
        delete_cursor_packet = deleted_cursor_history.data().general;
        delete_cursor_packet.current_frame = 4;
        deleted_cursor_history.set_general(delete_cursor_packet);
        deleted_cursor_history.undo();
        deleted_cursor_history.undo();
        check(deleted_cursor_history.data().general.frame_count == 8 &&
                  deleted_cursor_history.data().general.current_frame == 4,
              "deleted frame undo preserves later accepted cursor after General undo");
        deleted_cursor_history.redo();
        check(deleted_cursor_history.data().general.frame_count == 6 &&
                  deleted_cursor_history.data().general.current_frame == 4,
              "deleted frame redo keeps an in-bounds later cursor");
        const auto frame_delete_path = temp.path / "deleted-frames.sxf";
        frame_delete.save(frame_delete_path);
        check(ScoreDocument::open(frame_delete_path).data() == frame_deleted,
              "actual deleted frames native save and reopen");
        ScoreDocument original_snapshot(frames);
        original_snapshot.delete_frames(1, 2);
        original_snapshot.undo();
        auto& restored_live = const_cast<ScoreData&>(original_snapshot.data());
        restored_live.primary_layers[0].cells[1] = cel("88");
        restored_live.derived_layers[1].cells[2] = cel("99");
        restored_live.voice[1] = Bytes{9, 8, 7, 6, 5, 4};
        restored_live.direction = ascii("retained owner");
        restored_live.general.page = 77;
        original_snapshot.redo();
        original_snapshot.undo();
        auto original_expected = frames;
        original_expected.general.current_frame = 3;
        original_expected.direction = ascii("retained owner");
        original_expected.general.page = 77;
        check(original_snapshot.data() == original_expected,
              "delete history keeps original snapshot across redo without refreshing edited restored range");
        auto inbounds_frames = frame_inserted;
        inbounds_frames.general.current_frame = 3;
        ScoreDocument front_delete(inbounds_frames);
        front_delete.delete_frames(0, 2);
        check(front_delete.data().general.current_frame == 3 && front_delete.data().general.current_layer == 1 &&
                  front_delete.data().primary_layers[0].cells[0] == ScoreCell{},
              "deletion before in-bounds frame cursor keeps numeric cursor instead of shifting it");
        front_delete.undo();
        check(front_delete.data() == inbounds_frames,
              "front deletion undo restores forward record order without cursor restore");
        ScoreDocument final_slice(frames);
        check(final_slice.delete_frames(-1, std::numeric_limits<std::size_t>::max()) &&
                  final_slice.data().general.frame_count == 4 &&
                  final_slice.data().primary_layers[0].cells.back() == cel("4") &&
                  final_slice.data().general.current_frame == 3,
              "minus-one removes final capped slice with overflowing requested count safely");
        final_slice.undo();
        auto final_restored = frames;
        final_restored.general.current_frame = 3;
        check(final_slice.data() == final_restored,
              "final slice undo restores original records while cursor stays clamped");
        ScoreDocument capped_front(frames);
        check(capped_front.delete_frames(0, std::numeric_limits<std::size_t>::max()) &&
                  capped_front.data().primary_layers[0].cells[0] == cel("3") &&
                  capped_front.data().general.frame_count == 4,
              "huge explicit deletion count caps before integer conversion");
        auto near_limit = accepted_new;
        near_limit.frame_count = 5999;
        ScoreDocument maximum_frame_doc(ScoreDocument::create(near_limit));
        check(maximum_frame_doc.insert_frames(-1, std::numeric_limits<std::size_t>::max()) &&
                  maximum_frame_doc.data().general.frame_count == 6000,
              "huge insertion count caps to native maximum before conversion");
        maximum_frame_doc.undo();
        maximum_frame_doc.redo();
        maximum_frame_doc.set_general(maximum_frame_doc.data().general);
        maximum_frame_doc.undo();
        const auto maximum_generation = maximum_frame_doc.state_generation();
        const auto maximum_bytes = encode_score(maximum_frame_doc.data());
        check(!maximum_frame_doc.insert_frames(-1, 1) && maximum_frame_doc.state_generation() == maximum_generation &&
                  encode_score(maximum_frame_doc.data()) == maximum_bytes && maximum_frame_doc.can_redo(),
              "6000-frame insertion gate preserves current revision generation and redo");
        ScoreDocument minimum_frames(ScoreDocument::create(accepted_new));
        minimum_frames.set_general(minimum_frames.data().general);
        minimum_frames.undo();
        const auto minimum_generation = minimum_frames.state_generation();
        const auto minimum_bytes = encode_score(minimum_frames.data());
        check(!minimum_frames.delete_frames(-1, 1) && minimum_frames.state_generation() == minimum_generation &&
                  encode_score(minimum_frames.data()) == minimum_bytes && minimum_frames.can_redo() &&
                  !minimum_frames.modified(),
              "four-frame deletion gate preserves clean history generation and redo");
        ScoreDocument invalid_frames(frames);
        const auto invalid_frame_bytes = encode_score(frames);
        for (std::int32_t index : {-2, 7, std::numeric_limits<std::int32_t>::max()})
            rejects([&] { invalid_frames.insert_frames(index, 1); }, "invalid frame insert gap rejects before capping");
        for (std::int32_t index : {-2, 6, std::numeric_limits<std::int32_t>::max()})
            rejects([&] { invalid_frames.delete_frames(index, std::numeric_limits<std::size_t>::max()); },
                    "invalid frame deletion index rejects before capping");
        rejects([&] { invalid_frames.insert_frames(0, 0); }, "zero frame insertion count rejects");
        rejects([&] { invalid_frames.delete_frames(0, 0); }, "zero frame deletion count rejects");
        rejects([&] { maximum_frame_doc.insert_frames(6001, 1); },
                "invalid insertion index rejects even at maximum gate");
        rejects([&] { minimum_frames.delete_frames(4, 1); }, "invalid deletion index rejects even at minimum gate");
        rejects(
            [&] { invalid_frames.transact("nested frame insert", [&](auto&) { invalid_frames.insert_frames(0, 1); }); },
            "nested frame insert rejects");
        rejects(
            [&] { invalid_frames.transact("nested frame delete", [&](auto&) { invalid_frames.delete_frames(0, 1); }); },
            "nested frame delete rejects");
        check(encode_score(invalid_frames.data()) == invalid_frame_bytes && invalid_frames.state_generation() == 0 &&
                  !invalid_frames.modified() && !invalid_frames.can_undo(),
              "rejected frame commands leave bytes history generation and dirty state untouched");
        for (bool insert : {false, true}) {
            ScoreDocument opaque_frames(extended_copy);
            const auto old_opaque = encode_score(opaque_frames.data());
            check(insert ? opaque_frames.insert_frames(0, 1) : opaque_frames.delete_frames(0, 1),
                  "adjust=false frame command accepts supported nonempty motion data");
            opaque_frames.undo();
            check(encode_score(opaque_frames.data()) == old_opaque && !opaque_frames.modified() &&
                      !opaque_frames.can_undo(),
                  "frame object history restores supported opaque fields and transport tails");
        }
        auto object_tail = frames;
        object_tail.objects.push_back(0xa1);
        ScoreDocument unknown_frame_objects(object_tail);
        check(unknown_frame_objects.insert_frames(0, 1) && unknown_frame_objects.data().objects == object_tail.objects,
              "untouched insert preserves empty-collection suffix");
        auto frame_transport = transported;
        frame_transport.objects = Bytes(8);
        const auto frame_transport_path = temp.path / "frame-transport.sxf";
        write_file_atomic(frame_transport_path, encode_score(frame_transport));
        auto frame_transport_doc = ScoreDocument::open(frame_transport_path);
        frame_transport_doc.insert_frames(2, 1);
        check(frame_transport_doc.data().primary_layers[1].cells[2].marker == 0 &&
                  frame_transport_doc.data().primary_layers[1].cells[2].label == std::array<std::uint8_t, 8>{} &&
                  frame_transport_doc.data().primary_layers[1].cells[2].suffix == Bytes(4) &&
                  frame_transport_doc.data().voice[2] == Bytes(frame_transport.voice_stride),
              "blank inserted frame zero-fills retained stride extensions as rebuild transport policy");
        check(frame_transport_doc.data().sound_reference == frame_transport.sound_reference &&
                  frame_transport_doc.data().sound_suffix == frame_transport.sound_suffix &&
                  frame_transport_doc.data().general.suffix == frame_transport.general.suffix &&
                  frame_transport_doc.data().primary_suffix == frame_transport.primary_suffix &&
                  frame_transport_doc.data().direction_suffix == frame_transport.direction_suffix &&
                  frame_transport_doc.data().trailing == frame_transport.trailing,
              "frame insertion preserves unrelated audio section and general raw tails");
        const auto transported_frames = frame_transport_doc.data();
        frame_transport_doc.save(temp.path / "frame-transport-insert.sxf");
        check(ScoreDocument::open(temp.path / "frame-transport-insert.sxf").data() == transported_frames,
              "frame insertion with retained extensions and relative audio actually saves and reopens");
        frame_transport_doc.undo();
        check(frame_transport_doc.data() == frame_transport,
              "insert undo restores exact extended cells voice and section suffixes");
        frame_transport_doc.delete_frames(2, 3);
        frame_transport_doc.undo();
        check(frame_transport_doc.data() == frame_transport,
              "delete original snapshot includes whole native raw labels and retained cell voice suffixes");
        auto large_stride = ScoreDocument::create(accepted_new).data();
        large_stride.primary_layers[0].cell_stride = 1024U * 1024U;
        for (auto& cell : large_stride.primary_layers[0].cells)
            cell.suffix.resize(large_stride.primary_layers[0].cell_stride - 10);
        ScoreDocument growth_limited(large_stride);
        rejects([&] { growth_limited.insert_frames(0, 5996); },
                "serialized frame growth rejects before allocating an oversized extension rectangle");
        check(growth_limited.data() == large_stride && !growth_limited.modified() && !growth_limited.can_undo() &&
                  growth_limited.state_generation() == 0,
              "frame resource failure preserves live state and history");
        ScoreDocument failed_replay(frames);
        failed_replay.delete_frames(1, 1);
        auto& changed_stride = const_cast<ScoreData&>(failed_replay.data());
        changed_stride.primary_layers[0].cell_stride = 11;
        for (auto& cell : changed_stride.primary_layers[0].cells)
            cell.suffix = {0x42};
        const auto replay_before = failed_replay.data();
        const auto replay_generation = failed_replay.state_generation();
        rejects([&] { failed_replay.undo(); }, "incompatible retained stride rejects restored frame candidate");
        check(failed_replay.data() == replay_before && failed_replay.state_generation() == replay_generation &&
                  failed_replay.can_undo() && !failed_replay.can_redo(),
              "failed frame replay keeps model and both history stacks atomic");
        ScoreDocument assigned_frames(frames);
        assigned_frames = frame_insert;
        assigned_frames.undo();
        check(assigned_frames.data() == frames && assigned_frames.modified(),
              "frame insertion selective history survives copy assignment");
        ScoreDocument moved_frames(std::move(assigned_frames));
        moved_frames.redo();
        check(moved_frames.data() == frame_inserted && !moved_frames.modified(),
              "frame insertion selective history survives move construction");
        ScoreDocument copied_deleted(frame_delete);
        copied_deleted.undo();
        check(copied_deleted.data() == frame_restored && copied_deleted.modified(),
              "original deleted frame buffer survives copied history");
        ScoreDocument moved_frame_delete(frames);
        moved_frame_delete = std::move(copied_deleted);
        moved_frame_delete.redo();
        check(moved_frame_delete.data() == frame_deleted && !moved_frame_delete.modified(),
              "original deleted frame buffer survives move assignment");
        ScoreDocument branch_frames(frames);
        branch_frames.insert_frames(0, 1);
        branch_frames.undo();
        branch_frames.delete_frames(0, 1);
        check(!branch_frames.can_redo() && branch_frames.modified(), "accepted frame command clears earlier redo");
        auto native_frames = ScoreDocument::open(fixture);
        native_frames.insert_frames(1, 2);
        const auto native_frame_result = native_frames.data();
        native_frames.save(temp.path / "native-insert-frames.sxf");
        check(ScoreDocument::open(temp.path / "native-insert-frames.sxf").data() == native_frame_result,
              "controlled native fixture supports actual frame insertion and save reopen");
        native_frames.undo();
        check(encode_score(native_frames.data()) == bytes,
              "native fixture frame insertion undo restores byte-exact original file");
        ScoreDocument save_frames(frames);
        const auto frame_protected = temp.path / "frame-protected.sxf";
        write_file_atomic(frame_protected, ascii("keep"));
        rejects(
            [&] {
                save_frames.save(frame_protected, [&] {
                    save_frames.insert_frames(1, 1);
                    return false;
                });
            },
            "frame command during save callback rejects stale output");
        check(read_file(frame_protected) == ascii("keep") && save_frames.data().general.frame_count == 7 &&
                  save_frames.modified() && save_frames.can_undo(),
              "stale frame save preserves destination and accepted new frame command");
        save_frames.undo();
        check(save_frames.data() == frames && !save_frames.modified(),
              "callback frame command remains independently undoable");
        ScoreDocument general_grow(frames);
        auto grow_packet = frames.general;
        grow_packet.frame_count = 8;
        grow_packet.layer_count = 3;
        grow_packet.current_frame = 7;
        grow_packet.current_layer = 2;
        grow_packet.fps = 48;
        grow_packet.scene = {0, 0, 0, 3, 'Q', 0, 0xcc, 0xdd};
        grow_packet.cut = {0, 0, 0, 4, 'R', 0, 0xee, 0xff};
        grow_packet.frame_display = 5;
        grow_packet.guide_line = 7;
        grow_packet.page = 72;
        auto grown = frames;
        grown.general = grow_packet;
        grown.general.current_frame = 5;
        grown.general.current_layer = 1;
        grown.primary_layers[0].cells = {cel("1"), cel("2"), cel("3"), cel("4"), cel("5"), cel("6"), {}, {}};
        grown.primary_layers[1].cells = {cel("11"), cel("12"), cel("13"), cel("14"), cel("15"), cel("16"), {}, {}};
        grown.derived_layers[0].cells = {cel("101"), cel("102"), cel("103"), cel("104"),
                                         cel("105"), cel("106"), {},         {}};
        grown.derived_layers[1].cells = {cel("111"), cel("112"), cel("113"), cel("114"),
                                         cel("115"), cel("116"), {},         {}};
        ScoreLayer grown_row;
        grown_row.name = ascii("C");
        grown_row.cells.resize(8);
        grown.primary_layers.push_back(grown_row);
        grown.derived_layers.push_back(grown_row);
        grown.voice.push_back(Bytes(6));
        grown.voice.push_back(Bytes(6));
        check(general_grow.set_general(grow_packet) && general_grow.modified() && general_grow.data() == grown,
              "literal F6L2 to F8L3 General compound grows layers then tail frames and six raw metadata fields");
        check(general_grow.data().general.current_frame == 5 && general_grow.data().general.current_layer == 1,
              "dimension-changing General ignores accepted valid cursors and retains current ones");
        general_grow.undo();
        check(general_grow.data() == frames && !general_grow.modified() && !general_grow.can_undo() &&
                  general_grow.can_redo(),
              "one compound Undo reverses metadata frames and layer children");
        general_grow.redo();
        check(general_grow.data() == grown && general_grow.modified() && !general_grow.can_redo(),
              "one compound Redo replays layer frames and metadata children forward");
        const auto general_grown_path = temp.path / "general-dimensions-grow.sxf";
        general_grow.save(general_grown_path);
        check(ScoreDocument::open(general_grown_path).data() == grown && !general_grow.modified(),
              "dimension-growing General actually saves and reopens SXF");
        general_grow.undo();
        check(general_grow.modified() && general_grow.data() == frames,
              "compound Undo after save restores original geometry and dirty revision");
        general_grow.redo();
        check(!general_grow.modified(), "compound Redo reaches saved revision");
        auto shrink_source = grown;
        shrink_source.general.current_frame = 7;
        shrink_source.general.current_layer = 2;
        shrink_source.primary_layers[0].cells[6] = cel("7");
        shrink_source.primary_layers[0].cells[7] = cel("8");
        shrink_source.derived_layers[1].cells[6] = cel("117");
        shrink_source.derived_layers[1].cells[7] = cel("118");
        shrink_source.primary_layers[2].cells[0] = cel("51");
        shrink_source.primary_layers[2].cells[7] = cel("58");
        shrink_source.derived_layers[2].cells[1] = cel("152");
        shrink_source.derived_layers[2].field = 0;
        shrink_source.primary_layers[2].name = ascii("C primary");
        shrink_source.derived_layers[2].name = ascii("C derived");
        shrink_source.voice[6] = {61, 62, 63, 64, 65, 66};
        shrink_source.voice[7] = {71, 72, 73, 74, 75, 76};
        ScoreDocument general_shrink(shrink_source);
        auto shrink_packet = frames.general;
        shrink_packet.current_frame = 7;
        shrink_packet.current_layer = 2;
        check(
            general_shrink.set_general(shrink_packet) && general_shrink.data() == frames,
            "literal F8L3 to F6L2 General compound removes last layer at old F then captures surviving tail frames and clamps live cursors");
        general_shrink.undo();
        auto shrink_undo = shrink_source;
        shrink_undo.general.current_frame = 5;
        shrink_undo.general.current_layer = 1;
        check(general_shrink.data() == shrink_undo && !general_shrink.modified() && !general_shrink.can_undo(),
              "compound delete Undo restores whole old-F pair and original tail buffers while cursors stay clamped");
        general_shrink.redo();
        check(general_shrink.data() == frames, "compound delete Redo removes fixed slices and pair");
        const auto general_shrunk_path = temp.path / "general-dimensions-shrink.sxf";
        general_shrink.save(general_shrunk_path);
        check(ScoreDocument::open(general_shrunk_path).data() == frames && !general_shrink.modified(),
              "dimension-shrinking General actually saves and reopens SXF");
        for (auto dims : {std::pair{4, 3}, std::pair{8, 1}, std::pair{6, 3}, std::pair{4, 2}}) {
            ScoreDocument mixed_dimensions(frames);
            auto packet = frames.general;
            packet.frame_count = dims.first;
            packet.layer_count = dims.second;
            packet.current_frame = std::numeric_limits<std::int32_t>::max();
            packet.current_layer = -123;
            check(mixed_dimensions.set_general(packet),
                  "General mixed dimension packet accepts despite ignored invalid cursor fields");
            check(mixed_dimensions.data().general.frame_count == dims.first &&
                      mixed_dimensions.data().general.layer_count == dims.second &&
                      mixed_dimensions.data().general.current_frame == std::min(5, dims.first - 1) &&
                      mixed_dimensions.data().general.current_layer == std::min(1, dims.second - 1),
                  "General mixed grow and shrink clamps only existing cursors");
            const auto mixed = mixed_dimensions.data();
            mixed_dimensions.undo();
            auto restored = frames;
            restored.general.current_frame = std::min(5, dims.first - 1);
            restored.general.current_layer = std::min(1, dims.second - 1);
            check(mixed_dimensions.data() == restored && !mixed_dimensions.modified() && !mixed_dimensions.can_undo(),
                  "mixed two-axis General is one atomic reverse-order history item");
            mixed_dimensions.redo();
            check(mixed_dimensions.data() == mixed,
                  "mixed two-axis General forward replay preserves topology and records");
        }
        auto naming_source = frames;
        naming_source.primary_layers[0].name = ascii("a");
        naming_source.primary_layers[1].name = ascii("C");
        naming_source.derived_layers[0].name = ascii("B");
        naming_source.derived_layers[1].name = ascii("D");
        ScoreDocument naming_general(naming_source);
        auto naming_packet = naming_source.general;
        naming_packet.layer_count = 5;
        naming_general.set_general(naming_packet);
        check(naming_general.data().primary_layers[2].name == ascii("B") &&
                  naming_general.data().primary_layers[3].name == ascii("D") &&
                  naming_general.data().primary_layers[4].name == ascii("E") &&
                  naming_general.data().derived_layers[2].name == ascii("B"),
              "each grown pair restarts unused-name scan at A ignoring Derived names and folding Primary ASCII case");
        naming_general.undo();
        check(naming_general.data() == naming_source,
              "automatic paired names undo leaves differing old Primary Derived names untouched");
        auto nul_name_source = frames;
        nul_name_source.primary_layers[0].name = {'a', 0, 'x'};
        nul_name_source.primary_layers[1].name = {0x81, 0x40};
        ScoreDocument nul_name_general(nul_name_source);
        auto nul_name_packet = nul_name_source.general;
        nul_name_packet.layer_count = 3;
        nul_name_general.set_general(nul_name_packet);
        check(nul_name_general.data().primary_layers[2].name == ascii("B") &&
                  nul_name_general.data().primary_layers[0].name == Bytes{'a', 0, 'x'} &&
                  nul_name_general.data().primary_layers[1].name == Bytes{0x81, 0x40},
              "native name comparison stops at NUL while preserving raw existing name bytes");
        auto boundary_general = accepted_new;
        boundary_general.layer_count = 26;
        ScoreDocument boundary_names(ScoreDocument::create(boundary_general));
        auto boundary_packet = boundary_names.data().general;
        boundary_packet.layer_count = 53;
        boundary_names.set_general(boundary_packet);
        check(boundary_names.data().primary_layers[26].name == ascii("AA") &&
                  boundary_names.data().primary_layers[51].name == ascii("AZ") &&
                  boundary_names.data().primary_layers[52].name == ascii("BA"),
              "unused-name growth crosses Z AA AZ BA native boundaries");
        boundary_names.undo();
        check(boundary_names.data().general.layer_count == 26 && !boundary_names.can_undo(),
              "multi-layer naming growth remains one history item");
        boundary_names.redo();
        boundary_packet = boundary_names.data().general;
        boundary_packet.layer_count = 100;
        boundary_names.set_general(boundary_packet);
        check(boundary_names.data().primary_layers[99].name == ascii("CV"),
              "unused-name growth reaches CV at 100-layer bound");
        ScoreDocument live_growth(frames);
        live_growth.set_general(grow_packet);
        auto& live_grown = const_cast<ScoreData&>(live_growth.data());
        live_grown.primary_layers[2].name = ascii("actual grown primary");
        live_grown.derived_layers[2].field = 0;
        live_grown.primary_layers[2].cells[0] = cel("51");
        live_grown.primary_layers[2].cells[7] = cel("58");
        live_grown.derived_layers[0].cells[7] = cel("19");
        live_grown.voice[7] = {7, 7, 7, 7, 7, 7};
        live_grown.direction = ascii("live General owner");
        live_grown.general.settings[5] = 0xcafe;
        live_grown.general.current_frame = 7;
        live_grown.general.current_layer = 2;
        live_growth.set_lane_visible(ScoreLane::Direction, false);
        live_growth.undo();
        check(live_growth.data().general.current_frame == 5 && live_growth.data().general.current_layer == 1 &&
                  live_growth.data().general.settings[5] == 0xcafe &&
                  live_growth.data().direction == ascii("live General owner") &&
                  !live_growth.data().general.visibility[5],
              "compound Undo preserves live settings direction visibility and applies structural cursor clamps");
        live_growth.redo();
        auto live_grown_expected = grown;
        live_grown_expected.primary_layers[2].name = ascii("actual grown primary");
        live_grown_expected.derived_layers[2].field = 0;
        live_grown_expected.primary_layers[2].cells[0] = cel("51");
        live_grown_expected.direction = ascii("live General owner");
        live_grown_expected.general.settings[5] = 0xcafe;
        live_grown_expected.general.visibility[5] = 0;
        check(live_growth.data() == live_grown_expected,
              "compound growth Redo restores actual detached old-F pair but zeroes new tail cells and voice");
        ScoreDocument live_shrink(shrink_source);
        live_shrink.set_general(shrink_packet);
        live_shrink.undo();
        auto& live_restored = const_cast<ScoreData&>(live_shrink.data());
        live_restored.primary_layers[2].name = ascii("actual detached");
        live_restored.derived_layers[2].cells[7] = cel("99");
        live_restored.primary_layers[0].cells[7] = cel("88");
        live_restored.voice[7] = {8, 8, 8, 8, 8, 8};
        live_restored.direction = ascii("retain shrink owner");
        live_shrink.redo();
        live_shrink.undo();
        auto live_shrink_expected = shrink_undo;
        live_shrink_expected.primary_layers[2].name = ascii("actual detached");
        live_shrink_expected.derived_layers[2].cells[7] = cel("99");
        live_shrink_expected.direction = ascii("retain shrink owner");
        check(
            live_shrink.data() == live_shrink_expected,
            "compound shrink replays actual detached whole pair and original surviving-frame buffer without recapture");
        ScoreDocument history_cursor(shrink_source);
        history_cursor.set_general(shrink_packet);
        auto current_packet = history_cursor.data().general;
        current_packet.current_frame = 3;
        current_packet.current_layer = 0;
        history_cursor.set_general(current_packet);
        history_cursor.undo();
        history_cursor.undo();
        auto retained_cursor = shrink_source;
        retained_cursor.general.current_frame = 3;
        retained_cursor.general.current_layer = 0;
        check(history_cursor.data() == retained_cursor,
              "same-dimension General cursor update survives later compound Undo");
        history_cursor.redo();
        check(history_cursor.data().general.current_frame == 3 && history_cursor.data().general.current_layer == 0,
              "compound Redo preserves in-bounds later accepted cursors");
        ScoreDocument extended_general(frame_transport);
        auto extension_packet = frame_transport.general;
        extension_packet.frame_count += 2;
        extension_packet.layer_count += 1;
        extension_packet.current_frame = -99;
        extension_packet.current_layer = 999;
        extended_general.set_general(extension_packet);
        check(extended_general.data().primary_layers[1].cells[frame_transport.general.frame_count].suffix == Bytes(4) &&
                  extended_general.data().primary_layers.back().cell_stride == 10 &&
                  extended_general.data().primary_layers.back().suffix.empty() &&
                  extended_general.data().voice.back() == Bytes(frame_transport.voice_stride),
              "General growth zero-fills retained old stride extensions but new pairs use native stride10");
        check(extended_general.data().sound_reference == frame_transport.sound_reference &&
                  extended_general.data().sound_suffix == frame_transport.sound_suffix &&
                  extended_general.data().general.suffix == frame_transport.general.suffix &&
                  extended_general.data().direction_suffix == frame_transport.direction_suffix &&
                  extended_general.data().primary_suffix == frame_transport.primary_suffix &&
                  extended_general.data().trailing == frame_transport.trailing,
              "General compound preserves unrelated audio and opaque section tails");
        extended_general.undo();
        check(extended_general.data() == frame_transport,
              "General compound undo restores exact extended transport payload");
        const auto extended_general_path = temp.path / "extended-general-source.sxf";
        write_file_atomic(extended_general_path, encode_score(frame_transport));
        auto audio_general = ScoreDocument::open(extended_general_path);
        audio_general.set_general(extension_packet);
        const auto extended_grown = audio_general.data();
        audio_general.save(temp.path / "extended-general-grown.sxf");
        check(ScoreDocument::open(temp.path / "extended-general-grown.sxf").data() == extended_grown,
              "General dimensions with relative sound and extended cells save and reopen in physical folder");
        const auto audio_general_generation = audio_general.state_generation();
        rejects([&] { audio_general.save(other / "general-audio.sxf"); },
                "General dimensions preserve foreign-folder audio relocation rejection");
        check(audio_general.state_generation() == audio_general_generation && !audio_general.modified(),
              "foreign-folder audio rejection preserves saved General compound revision");
        ScoreDocument opaque_dimensions(extended_copy);
        const auto opaque_dimensions_bytes = encode_score(opaque_dimensions.data());
        for (bool layers : {false, true}) {
            auto packet = opaque_dimensions.data().general;
            if (layers)
                ++packet.layer_count;
            else
                ++packet.frame_count;
            check(opaque_dimensions.set_general(packet),
                  "General dimensions accept supported motion data and preserve first-list anchors");
            opaque_dimensions.undo();
        }
        check(encode_score(opaque_dimensions.data()) == opaque_dimensions_bytes && !opaque_dimensions.can_undo() &&
                  !opaque_dimensions.modified(),
              "General object cleanup undo preserves motion fields and raw transport tails");
        ScoreDocument unknown_dimensions(object_tail);
        auto unknown_packet = object_tail.general;
        ++unknown_packet.layer_count;
        check(unknown_dimensions.set_general(unknown_packet) &&
                  unknown_dimensions.data().objects == object_tail.objects,
              "General dimensions preserve empty-object suffix");
        ScoreDocument invalid_dimensions(frames);
        for (auto pair : {std::pair{3, 2}, std::pair{6001, 2}, std::pair{6, 0}, std::pair{6, 101}}) {
            auto packet = frames.general;
            packet.frame_count = pair.first;
            packet.layer_count = pair.second;
            rejects([&] { invalid_dimensions.set_general(packet); },
                    "General invalid dimensions reject before geometry allocation");
        }
        auto altered_packet = grow_packet;
        altered_packet.settings[5] ^= 1;
        rejects([&] { invalid_dimensions.set_general(altered_packet); },
                "dimension branch rejects changed explicit settings");
        altered_packet = grow_packet;
        altered_packet.visibility[0] ^= 1;
        rejects([&] { invalid_dimensions.set_general(altered_packet); }, "dimension branch rejects changed visibility");
        altered_packet = grow_packet;
        altered_packet.suffix.push_back(1);
        rejects([&] { invalid_dimensions.set_general(altered_packet); },
                "dimension branch rejects changed General suffix");
        altered_packet = grow_packet;
        altered_packet.fps = 0;
        rejects([&] { invalid_dimensions.set_general(altered_packet); }, "dimension branch rejects invalid metadata");
        rejects(
            [&] {
                invalid_dimensions.transact("nested General resize",
                                            [&](auto&) { invalid_dimensions.set_general(grow_packet); });
            },
            "nested General compound rejects");
        check(invalid_dimensions.data() == frames && !invalid_dimensions.modified() && !invalid_dimensions.can_undo() &&
                  invalid_dimensions.state_generation() == 0,
              "failed General dimension packets publish no model history or generation");
        ScoreDocument limited_general(large_stride);
        auto oversized_general = large_stride.general;
        oversized_general.layer_count = 2;
        oversized_general.frame_count = 6000;
        rejects([&] { limited_general.set_general(oversized_general); },
                "General frame growth preflight rejects after staged layer growth");
        check(limited_general.data() == large_stride && !limited_general.modified() && !limited_general.can_undo(),
              "late General resource rejection discards staged layer and compound allocation");
        ScoreDocument failed_compound(frames);
        auto small_packet = frames.general;
        small_packet.layer_count = 1;
        small_packet.frame_count = 4;
        small_packet.fps = 60;
        failed_compound.set_general(small_packet);
        auto& incompatible_compound = const_cast<ScoreData&>(failed_compound.data());
        incompatible_compound.primary_layers[0].cell_stride = 11;
        for (auto& cell : incompatible_compound.primary_layers[0].cells)
            cell.suffix = {0x42};
        const auto failed_compound_before = failed_compound.data();
        const auto failed_compound_generation = failed_compound.state_generation();
        rejects([&] { failed_compound.undo(); },
                "compound history rejects incompatible original frame stride after staged metadata restoration");
        check(failed_compound.data() == failed_compound_before &&
                  failed_compound.state_generation() == failed_compound_generation && failed_compound.can_undo() &&
                  !failed_compound.can_redo() && failed_compound.modified(),
              "failed compound replay atomically discards earlier child changes and opposite payloads");
        ScoreDocument copied_compound(general_grow);
        copied_compound.undo();
        check(copied_compound.data() == frames && copied_compound.modified(),
              "General compound survives copy construction with saved revision");
        ScoreDocument moved_compound(frames);
        moved_compound = std::move(copied_compound);
        moved_compound.redo();
        check(moved_compound.data() == grown && !moved_compound.modified(),
              "General compound survives move assignment and forward replay");
        ScoreDocument copied_shrink(frames);
        copied_shrink = general_shrink;
        copied_shrink.undo();
        check(copied_shrink.data() == shrink_undo && copied_shrink.modified(),
              "deleted pair and original frame strips survive compound copy assignment");
        ScoreDocument moved_shrink(std::move(copied_shrink));
        moved_shrink.redo();
        check(moved_shrink.data() == frames && !moved_shrink.modified(),
              "deleted compound survives move construction and forward replay");
        ScoreDocument branch_general(frames);
        branch_general.set_general(grow_packet);
        branch_general.undo();
        auto branch_packet = frames.general;
        branch_packet.layer_count = 1;
        branch_general.set_general(branch_packet);
        check(!branch_general.can_redo() && branch_general.modified(),
              "accepted General dimensions clear earlier redo");
        auto native_general = ScoreDocument::open(fixture);
        auto native_packet = native_general.data().general;
        native_packet.frame_count = 26;
        native_packet.layer_count = 7;
        native_general.set_general(native_packet);
        const auto resized_native = native_general.data();
        native_general.save(temp.path / "native-General-resize.sxf");
        check(ScoreDocument::open(temp.path / "native-General-resize.sxf").data() == resized_native,
              "controlled native fixture supports General compound dimensions through actual SXF save reopen");
        native_general.undo();
        check(encode_score(native_general.data()) == bytes,
              "native fixture compound Undo returns byte-exact initial SXF");
        ScoreDocument save_general(frames);
        const auto general_protected = temp.path / "general-protected.sxf";
        write_file_atomic(general_protected, ascii("keep General"));
        rejects(
            [&] {
                save_general.save(general_protected, [&] {
                    save_general.set_general(grow_packet);
                    return false;
                });
            },
            "accepted General dimensions during save reject stale prepared publication");
        check(read_file(general_protected) == ascii("keep General") && save_general.data() == grown &&
                  save_general.modified() && save_general.can_undo(),
              "stale save leaves accepted General compound and destination intact");
        save_general.undo();
        check(save_general.data() == frames && !save_general.modified(),
              "callback General compound remains one independent undo item");
        const auto motion_before = literal_hex(
            "0000000420040000002820040002000000410000000000000000000000010000000a000000140000001e000000280000000020040000002820040002000000420000000000000004000000060000000a000000140000001e000000280000000020040000002820040002000000430000000000000001000000070000000a000000140000001e000000280000000020040000002820040002000000440000000000000005000000040000000a000000140000001e000000280000000000000000");
        const auto motion_after = literal_hex(
            "0000000220040000002820040002000000410000000000000000000000010000000a000000140000001e000000280000000020040000002820040002000000430000000000000001000000030000000a000000140000001e000000280000000000000000");
        const auto motion_undo = literal_hex(
            "0000000420040000002820040002000000410000000000000000000000010000000a000000140000001e000000280000000020040000002820040002000000430000000000000001000000070000000a000000140000001e000000280000000020040000002820040002000000440000000000000005000000040000000a000000140000001e000000280000000020040000002820040002000000420000000000000004000000060000000a000000140000001e000000280000000000000000");
        auto motion_source = frame_inserted;
        motion_source.objects = motion_before;
        ScoreDocument motion_delete(motion_source);
        check(
            motion_delete.delete_frames(0, 4) && motion_delete.data().general.frame_count == 4 &&
                motion_delete.data().objects == motion_after,
            "native adjust=false deletes both-out-of-range motions and clamps a single anchor to literal100-byte output");
        motion_delete.undo();
        check(motion_delete.data().general.frame_count == 8 && motion_delete.data().objects == motion_undo &&
                  !motion_delete.can_undo() && !motion_delete.modified(),
              "motion Undo appends detached D then B around restored C yielding literal A C D B order");
        motion_delete.redo();
        check(motion_delete.data().objects == motion_after && motion_delete.data().general.current_frame == 3,
              "motion Redo uses stable private identities after append-order Undo");
        const auto motion_path = temp.path / "motion-frames.sxf";
        motion_delete.save(motion_path);
        check(ScoreDocument::open(motion_path).data().objects == motion_after && !motion_delete.modified(),
              "nonempty motion frame delete actually saves and reopens native SXF");
        motion_delete.undo();
        check(motion_delete.modified() && motion_delete.data().objects == motion_undo,
              "motion undo after save keeps native append history and dirties");
        motion_delete.redo();
        check(!motion_delete.modified(), "motion redo reaches saved revision");
        auto duplicate_objects = decode_score_objects(motion_before);
        for (auto& object : duplicate_objects.motion)
            object.common.field8 = 99;
        auto duplicate_source = motion_source;
        duplicate_source.objects = encode_score_objects(duplicate_objects, ScoreObjectsWriteMode::PreserveWire);
        ScoreDocument duplicate_motion(duplicate_source);
        duplicate_motion.delete_frames(0, 4);
        duplicate_motion.undo();
        duplicate_motion.redo();
        check(duplicate_motion.typed_objects().motion.size() == 2 &&
                  duplicate_motion.typed_objects().motion[0].common.frame0 == 0 &&
                  duplicate_motion.typed_objects().motion[1].common.frame0 == 1 &&
                  duplicate_motion.typed_objects().motion[1].common.frame1 == 3,
              "raw field8 duplicates are not identities for motion replay");
        ScoreDocument fixed_move(motion_source);
        fixed_move.delete_frames(0, 4);
        auto& moved_object = const_cast<ScoreObjects&>(fixed_move.typed_objects()).motion[1];
        moved_object.common.field28 = 81;
        moved_object.common.x0 = -17;
        fixed_move.undo();
        check(fixed_move.typed_objects().motion[1].common.field28 == 0 &&
                  fixed_move.typed_objects().motion[1].common.frame1 == 7,
              "motion first Undo restores full prestate including styles and points");
        fixed_move.redo();
        check(fixed_move.typed_objects().motion[1].common.field28 == 81 &&
                  fixed_move.typed_objects().motion[1].common.x0 == -17,
              "motion first Undo captures full poststate once");
        const_cast<ScoreObjects&>(fixed_move.typed_objects()).motion[1].common.field28 = 82;
        fixed_move.undo();
        fixed_move.redo();
        check(fixed_move.typed_objects().motion[1].common.field28 == 81,
              "later motion Undo does not refresh fixed Redo poststate");
        auto varied = duplicate_objects;
        varied.motion[0].common.kind_flags = 0x1001;
        varied.motion[0].common.frame1 = 7;
        varied.motion[0].common.suffix = {0xa1};
        varied.motion[0].attributes = ScoreArrowAttributes{0x1234, -7, 0xfedcba98, {0xa2}};
        varied.motion[1].common.kind_flags = 0x2002;
        varied.motion[1].common.frame0 = 7;
        varied.motion[1].common.frame1 = 1;
        varied.motion[1].attributes =
            ScoreTextAttributes{0x12345678, 0x87654321, -19, 37, Bytes{0x81, 0x40, 0x0d}, {0xa3}};
        varied.motion[2].common.kind_flags = 0x2008;
        varied.motion[3].common.kind_flags = 0x2010;
        varied.motion[3].common.frame0 = 1;
        varied.motion[3].common.frame1 = 7;
        varied.suffix = {0xa4};
        auto varied_source = motion_source;
        varied_source.objects = encode_score_objects(varied, ScoreObjectsWriteMode::PreserveWire);
        ScoreDocument varied_motion(varied_source);
        varied_motion.delete_frames(0, 4);
        auto varied_expected = varied;
        varied_expected.motion[0].common.frame1 = 3;
        varied_expected.motion[1].common.frame0 = 3;
        varied_expected.motion[2].common.frame1 = 3;
        varied_expected.motion[3].common.frame1 = 3;
        check(varied_motion.typed_objects() == varied_expected,
              "all typed motion styles coordinates flags strings and tails survive anchor-only adjustment");
        varied_motion.undo();
        check(varied_motion.typed_objects() == varied, "motion move-only Undo restores every type-specific field");
        const auto pencil_before = literal_hex(
            "000000000000000200000022000000050000000411223344000200010001000200020032000300030003000400040000000200040000001600000002000000055566778800020005000500060006000000020004");
        const auto pencil_after = literal_hex(
            "0000000000000003000000160000000200000004112233440002000100010002000200000002000400000016000000020000000555667788000200050005000600060000000200040000001600000002000000041122334400020003000300040004000000020004");
        check(pencil_before.size() == 84 && pencil_after.size() == 104,
              "independent split Pencil fixtures have84 and104 wire bytes");
        auto pencil_source = frame_inserted;
        pencil_source.objects = pencil_before;
        ScoreDocument pencil_general(pencil_source);
        auto pencil_packet = pencil_source.general;
        pencil_packet.frame_count = 4;
        pencil_packet.current_frame = 7;
        check(pencil_general.set_general(pencil_packet) && pencil_general.data().objects == pencil_after,
              "native General Pencil cleanup splits A5 plus B2 into A-head B A-tail with tail appended");
        pencil_general.undo();
        check(pencil_general.data().objects == pencil_before && !pencil_general.can_undo() &&
                  !pencil_general.modified(),
              "General Pencil snapshot restores original entire second collection in one compound Undo");
        pencil_general.redo();
        check(pencil_general.data().objects == pencil_after,
              "General Pencil fixed poststate Redo restores literal split collection");
        const auto pencil_path = temp.path / "pencil-General.sxf";
        pencil_general.save(pencil_path);
        check(ScoreDocument::open(pencil_path).data().objects == pencil_after,
              "nonempty Pencil General dimensions actually save and reopen SXF");
        auto both_source = motion_source;
        both_source.objects.resize(both_source.objects.size() - 4);
        both_source.objects.insert(both_source.objects.end(), pencil_before.begin() + 4, pencil_before.end());
        ScoreDocument general_both(both_source);
        auto both_packet = both_source.general;
        both_packet.frame_count = 4;
        general_both.set_general(both_packet);
        const auto both = general_both.typed_objects();
        check(both.motion == decode_score_objects(motion_before).motion &&
                  both.pencils == decode_score_objects(pencil_after).pencils,
              "General dimensions clean SECOND Pencil only and leave FIRST endpoints beyond new frame count");
        general_both.undo();
        check(general_both.data().objects == both_source.objects,
              "General first and second collection histories stay independent");
        ScoreDocument frame_both(both_source);
        frame_both.delete_frames(0, 4);
        check(frame_both.typed_objects().motion == decode_score_objects(motion_after).motion &&
                  frame_both.typed_objects().pencils == decode_score_objects(pencil_before).pencils,
              "adjust=false frame deletion changes FIRST only and never Pencil geometry");
        ScoreDocument fixed_pencil(pencil_source);
        fixed_pencil.set_general(pencil_packet);
        const_cast<ScoreObjects&>(fixed_pencil.typed_objects()).pencils[0].stroke_width = 81;
        fixed_pencil.undo();
        check(fixed_pencil.typed_objects().pencils[0].stroke_width == 4,
              "Pencil first Undo restores full initial scalar and point list");
        fixed_pencil.redo();
        check(fixed_pencil.typed_objects().pencils[0].stroke_width == 81,
              "Pencil first Undo captures full postlist once");
        const_cast<ScoreObjects&>(fixed_pencil.typed_objects()).pencils[0].stroke_width = 82;
        fixed_pencil.undo();
        fixed_pencil.redo();
        check(fixed_pencil.typed_objects().pencils[0].stroke_width == 81,
              "later Pencil Undo never refreshes fixed Redo postlist");
        auto cleanup_case = [&](std::uint16_t mode, std::vector<ScorePencilPoint> input,
                                std::vector<std::vector<ScorePencilPoint>> expected) {
            auto model = ScoreObjects{};
            ScorePencilObject value;
            value.mode = mode;
            value.coordinate_width = 4;
            value.stroke_width = -7;
            value.color = 0xfedcba98;
            value.points = std::move(input);
            value.points_suffix = {0xb1};
            value.mode_suffix = {0xb2};
            model.pencils.push_back(value);
            model.suffix = {0xb3};
            auto source = frame_inserted;
            source.objects = encode_score_objects(model, ScoreObjectsWriteMode::PreserveWire);
            ScoreDocument cleanup(source);
            auto packet = source.general;
            packet.frame_count = 4;
            cleanup.set_general(packet);
            check(cleanup.typed_objects().pencils.size() == expected.size(), "Pencil closed cleanup row count");
            for (std::size_t i = 0; i < expected.size(); ++i)
                check(cleanup.typed_objects().pencils[i].points == expected[i] &&
                          cleanup.typed_objects().pencils[i].mode == mode &&
                          cleanup.typed_objects().pencils[i].stroke_width == -7 &&
                          cleanup.typed_objects().pencils[i].color == 0xfedcba98 &&
                          cleanup.typed_objects().pencils[i].points_suffix == Bytes{0xb1} &&
                          cleanup.typed_objects().pencils[i].mode_suffix == Bytes{0xb2},
                      "Pencil closed point oracle preserves scalar fields and rebuild tails");
            check(cleanup.typed_objects().suffix == Bytes{0xb3}, "Pencil cleanup preserves FF07 tail");
            cleanup.undo();
            check(cleanup.typed_objects().pencils == model.pencils,
                  "Pencil snapshot Undo restores original signed full typed model");
        };
        cleanup_case(4, {}, {{}});
        cleanup_case(4, {{39, 55}}, {{{39, 55}}});
        cleanup_case(4, {{40, 55}}, {});
        cleanup_case(4, {{39, 56}}, {});
        cleanup_case(4, {{1, 1}, {40, 1}}, {});
        cleanup_case(4, {{-1, -1}}, {{{-1, -1}}});
        cleanup_case(0, {{0, 1}}, {});
        cleanup_case(65535, {{-1, 1}}, {{{-1, 1}}});
        for (auto mode : {std::uint16_t(1), std::uint16_t(2), std::uint16_t(4), std::uint16_t(8), std::uint16_t(16)}) {
            const auto width = mode == 1 || mode == 2 ? 64 : (mode == 4 ? 40 : (mode == 8 ? 52 : 192));
            cleanup_case(mode, {{width - 1, 55}}, {{{width - 1, 55}}});
            cleanup_case(mode, {{width, 55}}, {});
        }
        cleanup_case(4, {{40, 1}, {1, 1}, {2, 2}}, {{{1, 1}, {2, 2}}});
        cleanup_case(4, {{1, 1}, {2, 2}, {40, 1}}, {{{1, 1}, {2, 2}}});
        cleanup_case(4, {{1, 1}, {40, 1}, {2, 2}, {3, 3}}, {{{2, 2}, {3, 3}}});
        cleanup_case(4, {{1, 1}, {2, 2}, {40, 1}, {3, 3}}, {{{1, 1}, {2, 2}}});
        cleanup_case(4, {{40, 1}, {1, 1}, {40, 1}}, {});
        const auto signed_wire = literal_hex(
            "00000000000000010000001e0000000200000004112233440004ffffffff000000020000000300000004000000020004");
        auto signed_source = frame_inserted;
        signed_source.objects = signed_wire;
        ScoreDocument signed_live(signed_source);
        check(signed_live.typed_objects().pencils[0].points[0].x == -1,
              "typed read exposes original signed live coordinate");
        signed_live.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("88"));
        auto signed_packet = signed_source.general;
        signed_packet.frame_count = 4;
        signed_live.set_general(signed_packet);
        check(signed_live.typed_objects().pencils[0].points[0].x == -1 &&
                  decode_score_objects(signed_live.data().objects).pencils[0].points[0].x == 65535,
              "General semantic edit keeps negative live value while raw transport mirror uses native low16 encoding");
        signed_live.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("89"));
        signed_live.undo();
        signed_live.undo();
        signed_live.undo();
        check(signed_live.typed_objects().pencils[0].points[0].x == -1 && !signed_live.modified(),
              "older full exposure histories retain signed typed cache through mixed compound Undo");
        signed_live.redo();
        signed_live.redo();
        signed_live.redo();
        check(signed_live.typed_objects().pencils[0].points[0].x == -1,
              "mixed full and typed Redo never reparses low16 mirror as live state");
        const auto signed_path = temp.path / "signed-live.sxf";
        signed_live.save(signed_path);
        check(signed_live.typed_objects().pencils[0].points[0].x == -1 &&
                  ScoreDocument::open(signed_path).typed_objects().pencils[0].points[0].x == 65535,
              "actual save leaves signed live point unchanged while reopen reflects native serialization loss");
        ScoreDocument signed_copy(signed_live);
        signed_copy.undo();
        check(signed_copy.typed_objects().pencils[0].points[0].x == -1,
              "copied older full history retains signed cache");
        ScoreDocument signed_move(std::move(signed_copy));
        signed_move.redo();
        check(signed_move.typed_objects().pencils[0].points[0].x == -1 && !signed_move.modified(),
              "moved signed live history reaches saved revision without normalization");
        ScoreDocument signed_assigned(signed_source);
        signed_assigned = signed_live;
        signed_assigned.undo();
        signed_assigned.redo();
        check(signed_assigned.typed_objects().pencils[0].points[0].x == -1,
              "copy assignment preserves typed cache and history");
        ScoreDocument signed_move_assigned(signed_source);
        signed_move_assigned = std::move(signed_assigned);
        check(signed_move_assigned.typed_objects().pencils[0].points[0].x == -1,
              "move assignment preserves signed current typed state");
        ScoreDocument copied_motion(motion_delete);
        copied_motion.undo();
        copied_motion.redo();
        check(copied_motion.data().objects == motion_after,
              "copied motion histories retain stable identities despite append Undo");
        ScoreDocument moved_motion(std::move(copied_motion));
        moved_motion.undo();
        moved_motion.redo();
        check(moved_motion.data().objects == motion_after, "moved motion histories retain private identities");
        auto rejected_objects = motion_before;
        rejected_objects[4] = 0x10;
        auto invalid_object_source = motion_source;
        invalid_object_source.objects = rejected_objects;
        ScoreDocument bad_projection(invalid_object_source);
        const auto rejection_generation = bad_projection.state_generation();
        rejects([&] { bad_projection.delete_frames(0, 1); }, "semantic frame delete rejects full outer-inner mismatch");
        auto invalid_object_packet = invalid_object_source.general;
        invalid_object_packet.frame_count = 4;
        rejects([&] { bad_projection.set_general(invalid_object_packet); },
                "General semantic cleanup rejects unsupported strict projection");
        check(bad_projection.data() == invalid_object_source &&
                  bad_projection.state_generation() == rejection_generation && !bad_projection.can_undo() &&
                  !bad_projection.modified(),
              "semantic typed admission failures leave model history cache and generation atomic");
        check(bad_projection.insert_frames(0, 1) && bad_projection.data().objects == rejected_objects,
              "adjust=false insertion preserves valid opaque bytes that typed projection declines");
        bad_projection.undo();
        bad_projection.redo();
        check(bad_projection.data().objects == rejected_objects, "opaque insert replay never requires typed hydration");
        auto identical_bad = bad_projection.data().general;
        check(bad_projection.set_general(identical_bad),
              "same-dimension General remains admitted for opaque incompatible objects");
        ScoreDocument stale_objects(motion_source);
        const auto protected_objects = temp.path / "object-protected.sxf";
        write_file_atomic(protected_objects, ascii("keep objects"));
        rejects(
            [&] {
                stale_objects.save(protected_objects, [&] {
                    stale_objects.delete_frames(0, 4);
                    return false;
                });
            },
            "object semantic mutation during save rejects stale publication");
        check(read_file(protected_objects) == ascii("keep objects") && stale_objects.data().objects == motion_after &&
                  stale_objects.modified(),
              "stale object save preserves accepted typed command and destination");
        stale_objects.undo();
        check(stale_objects.data().objects == motion_undo,
              "stale-save object command remains one independently undoable compound");
        const auto signed_saved_generation = signed_live.state_generation();
        const auto signed_saved_model = signed_live.typed_objects();
        rejects([&] { signed_live.save(protected_objects, [] { return true; }); },
                "typed live save cancellation rejects before destination publication");
        check(read_file(protected_objects) == ascii("keep objects") &&
                  signed_live.state_generation() == signed_saved_generation &&
                  signed_live.typed_objects() == signed_saved_model && !signed_live.modified(),
              "cancelled save preserves signed cache revision generation and destination");
        auto nul_source = motion_source;
        nul_source.objects = {0, 0, 0, 1, 0x20, 2, 0, 0, 0, 40};
        Bytes nul_common(40);
        nul_common[0] = 0x20;
        nul_common[1] = 2;
        nul_source.objects.insert(nul_source.objects.end(), nul_common.begin(), nul_common.end());
        nul_source.objects.insert(nul_source.objects.end(), {0, 0, 0, 21});
        nul_source.objects.resize(nul_source.objects.size() + 16);
        nul_source.objects.insert(nul_source.objects.end(), {0, 3, 'A', 0, 'B', 0, 0, 0, 0});
        ScoreDocument nul_objects(nul_source);
        rejects([&] { nul_objects.delete_frames(0, 1); },
                "TextNUL semantic deletion gate rejects without native truncation");
        auto nul_packet = nul_source.general;
        nul_packet.frame_count = 4;
        rejects([&] { nul_objects.set_general(nul_packet); },
                "TextNUL semantic General gate rejects without native truncation");
        check(nul_objects.data() == nul_source && !nul_objects.can_undo() && nul_objects.state_generation() == 0,
              "TextNUL object admission rejects atomically");
        check(nul_objects.insert_frames(0, 1) && nul_objects.data().objects == nul_source.objects,
              "opaque TextNUL survives untouched insertion without typed projection");
        ScoreDocument atomic_objects(motion_source);
        atomic_objects.delete_frames(0, 4);
        const_cast<ScoreObjects&>(atomic_objects.typed_objects()).motion[0].common.kind_flags = 3;
        const auto atomic_raw = atomic_objects.data();
        const auto atomic_typed = atomic_objects.typed_objects();
        const auto atomic_generation = atomic_objects.state_generation();
        rejects([&] { atomic_objects.undo(); },
                "invalid independently-owned live motion makes final mirrored replay validation fail");
        check(atomic_objects.data() == atomic_raw && atomic_objects.typed_objects() == atomic_typed &&
                  atomic_objects.state_generation() == atomic_generation && atomic_objects.can_undo() &&
                  !atomic_objects.can_redo(),
              "failed object compound replay preserves raw model typed cache history and generation atomically");
        const_cast<ScoreObjects&>(atomic_objects.typed_objects()).motion[0].common.kind_flags = 0x2004;
        atomic_objects.undo();
        check(atomic_objects.data().objects == motion_undo,
              "failed object replay retains original complete history for later successful Undo");
        ScoreObjects mass_model;
        mass_model.motion.assign(100001, decode_score_objects(motion_before).motion[1]);
        for (std::size_t i = 0; i < mass_model.motion.size(); ++i)
            mass_model.motion[i].common.field8 = std::int32_t(i);
        auto mass_source = motion_source;
        mass_source.objects = encode_score_objects(mass_model, ScoreObjectsWriteMode::PreserveWire);
        ScoreDocument mass_objects(mass_source);
        check(mass_objects.delete_frames(0, 4) && mass_objects.typed_objects().motion.empty(),
              "large motion collection deletes as one typed frame command");
        mass_objects.undo();
        check(mass_objects.typed_objects().motion.size() == 100001 &&
                  mass_objects.typed_objects().motion.front().common.field8 == 100000 &&
                  mass_objects.typed_objects().motion.back().common.field8 == 0,
              "large motion collection Undo appends reverse child order");
        mass_objects.redo();
        check(mass_objects.typed_objects().motion.empty() && !mass_objects.can_redo(),
              "large motion collection Redo resolves private identities independent of order");
        auto work_source = frame_inserted;
        ScoreObjects excessive_cleanup;
        ScorePencilObject long_invalid;
        long_invalid.mode = 4;
        long_invalid.points.assign(12000, {40, 1});
        excessive_cleanup.pencils.push_back(std::move(long_invalid));
        work_source.objects = encode_score_objects(excessive_cleanup, ScoreObjectsWriteMode::PreserveWire);
        ScoreDocument bounded_cleanup(work_source);
        auto work_packet = work_source.general;
        work_packet.frame_count = 4;
        check(bounded_cleanup.set_general(work_packet) && bounded_cleanup.can_undo(),
              "repeated Pencil cleanup completes as one edit");
        for (bool layers : {false, true}) {
            auto boundary_source = pencil_source;
            boundary_source.general.current_frame = boundary_source.general.current_layer = 0;
            boundary_source.trailing.resize((1u << 20) - encode_score(boundary_source).size());
            ScoreDocument boundary_doc(std::move(boundary_source));
            const auto original = encode_score(boundary_doc.data());
            auto packet = boundary_doc.data().general;
            if (layers)
                packet.layer_count = 1;
            else
                packet.frame_count = 4;
            check(boundary_doc.set_general(packet) && boundary_doc.data().objects == pencil_after,
                  "General admits Pencil split after dimensional shrink");
            check(encode_score(boundary_doc.data()).size() == (1u << 20) - (layers ? 170 : 164),
                  "Pencil split object growth and structural shrink have independent literal wire costs");
            boundary_doc.undo();
            check(encode_score(boundary_doc.data()) == original && !boundary_doc.modified() && !boundary_doc.can_undo(),
                  "General Undo budgets restored Pencil bytes before frame or layer attachment");
            boundary_doc.redo();
            check(boundary_doc.data().objects == pencil_after && boundary_doc.modified(),
                  "General Redo preserves fixed post-cleanup snapshot");
        }
        {
            auto boundary_source = motion_source;
            boundary_source.general.current_frame = boundary_source.general.current_layer = 0;
            boundary_source.trailing.resize((1u << 20) - encode_score(boundary_source).size());
            ScoreDocument boundary_doc(std::move(boundary_source));
            check(boundary_doc.delete_frames(0, 4) && encode_score(boundary_doc.data()).size() == (1u << 20) - 276,
                  "frame deletion admits literal motion and frame reduction");
            boundary_doc.undo();
            check(boundary_doc.data().objects == motion_undo &&
                      encode_score(boundary_doc.data()).size() == (1u << 20) && !boundary_doc.modified(),
                  "frame Undo flushes appended motion batch before structural growth preflight");
            boundary_doc.redo();
            check(boundary_doc.data().objects == motion_after &&
                      encode_score(boundary_doc.data()).size() == (1u << 20) - 276,
                  "frame Redo retains literal stable-identity result");
        }
        const auto adjust_before = literal_hex(
            "0000000420040000002820040002000000410000000000000000000000020000000a000000090000001e000000020000000020040000002820040002000000420000000000000003000000040000000a000000090000001e000000020000000020040000002820040002000000430000000000000001000000040000000a000000090000001e000000020000000020040000002820040002000000440000000000000006000000070000000a000000090000001e000000020000000000000000");
        const auto adjust_inserted = literal_hex(
            "0000000420040000002820040002000000410000000000000000000000020000000a000000090000001e000000020000000020040000002820040002000000420000000000000005000000060000000a000000090000001e000000020000000020040000002820040002000000430000000000000001000000060000000a000000090000001e000000020000000020040000002820040002000000440000000000000008000000090000000a000000090000001e000000020000000000000000");
        const auto adjust_deleted = literal_hex(
            "0000000320040000002820040002000000410000000000000000000000020000000a000000090000001e000000020000000020040000002820040002000000430000000000000001000000020000000a000000020000001e000000090000000020040000002820040002000000440000000000000004000000050000000a000000020000001e000000090000000000000000");
        const auto adjust_deleted_undo = literal_hex(
            "0000000420040000002820040002000000410000000000000000000000020000000a000000090000001e000000020000000020040000002820040002000000430000000000000001000000040000000a000000090000001e000000020000000020040000002820040002000000440000000000000006000000070000000a000000090000001e000000020000000020040000002820040002000000420000000000000003000000040000000a000000090000001e000000020000000000000000");
        auto adjust_source = frame_inserted;
        adjust_source.general.current_frame = 3;
        adjust_source.objects = adjust_before;
        ScoreDocument inserted_adjust(adjust_source);
        check(inserted_adjust.insert_frames(3, 2, true) && inserted_adjust.data().objects == adjust_inserted &&
                  inserted_adjust.data().general.frame_count == 10 && inserted_adjust.data().general.current_frame == 3,
              "independent192-byte native trueInsert fixture uses raw request and preserves points");
        check(inserted_adjust.data().primary_layers[0].cells[3] == ScoreCell{} &&
                  inserted_adjust.data().derived_layers[1].cells[4] == ScoreCell{} &&
                  inserted_adjust.data().voice[3] == Bytes(6) &&
                  inserted_adjust.data().primary_layers[0].cells[5] == adjust_source.primary_layers[0].cells[3],
              "adjusted insertion shifts real paired exposure and voice banks");
        inserted_adjust.undo();
        check(inserted_adjust.data() == adjust_source && !inserted_adjust.modified() && !inserted_adjust.can_undo(),
              "adjusted insert compound Undo restores motions before removing frames");
        inserted_adjust.redo();
        check(inserted_adjust.data().objects == adjust_inserted,
              "adjusted insert fixed poststate Redo restores independent literal wire");
        const auto adjusted_insert_path = temp.path / "adjusted-insert.sxf";
        inserted_adjust.save(adjusted_insert_path);
        check(ScoreDocument::open(adjusted_insert_path).data() == inserted_adjust.data() && !inserted_adjust.modified(),
              "adjusted insertion actually saves and reopens SXF");
        ScoreDocument deleted_adjust(adjust_source);
        check(deleted_adjust.delete_frames(3, 2, true) && deleted_adjust.data().objects == adjust_deleted &&
                  deleted_adjust.data().general.frame_count == 6 && deleted_adjust.data().general.current_frame == 3,
              "independent146-byte native trueDelete fixture keeps A and adjusts C D with branch-specific Y updates");
        deleted_adjust.undo();
        check(deleted_adjust.data().objects == adjust_deleted_undo && !deleted_adjust.can_undo() &&
                  !deleted_adjust.modified(),
              "adjusted delete Undo appends removed B after A C D");
        deleted_adjust.redo();
        check(deleted_adjust.data().objects == adjust_deleted,
              "adjusted delete private identities and fixed Move poststates survive append Undo");
        const auto adjusted_delete_path = temp.path / "adjusted-delete.sxf";
        deleted_adjust.save(adjusted_delete_path);
        check(ScoreDocument::open(adjusted_delete_path).data() == deleted_adjust.data(),
              "adjusted deletion actually saves and reopens SXF");
        auto base_adjust = decode_score_objects(adjust_before).motion[1];
        base_adjust.common.suffix = {0xa1};
        base_adjust.common.field28 = 0x12345678;
        auto adjusted_object = [&](std::int32_t f0, std::int32_t f1, std::int32_t y0 = 9, std::int32_t y1 = 2) {
            auto value = base_adjust;
            value.common.frame0 = f0;
            value.common.frame1 = f1;
            value.common.x0 = 10;
            value.common.x1 = 30;
            value.common.y0 = y0;
            value.common.y1 = y1;
            return value;
        };
        auto adjust_oracle = [&](bool insert, std::int32_t index, std::size_t count, const ScoreMotionObject& input,
                                 const std::optional<ScoreMotionObject>& expected, std::int32_t old_frames = 8) {
            auto packet = accepted_new;
            packet.frame_count = old_frames;
            packet.layer_count = 2;
            auto source = ScoreDocument::create(packet).data();
            source.general.current_frame = std::min(index, old_frames - 1);
            ScoreObjects model;
            model.motion.push_back(input);
            source.objects = encode_score_objects(model, ScoreObjectsWriteMode::PreserveWire);
            ScoreDocument target(source);
            check(insert ? target.insert_frames(index, count, true) : target.delete_frames(index, count, true),
                  "closed source-derived adjusted command admits native cursor==index input");
            check(target.typed_objects().motion.size() == (expected ? 1U : 0U) &&
                      (!expected || target.typed_objects().motion[0] == *expected),
                  "literal adjusted anchor point style and suffix oracle");
            target.undo();
            check(target.typed_objects().motion == model.motion && target.data().general.frame_count == old_frames &&
                      !target.modified() && !target.can_undo(),
                  "adjusted single-object history restores whole native prestate");
            target.redo();
            check(target.typed_objects().motion.size() == (expected ? 1U : 0U) &&
                      (!expected || target.typed_objects().motion[0] == *expected),
                  "adjusted single-object history fixed poststate Redo");
        };
        adjust_oracle(true, 3, 2, adjusted_object(0, 2), adjusted_object(0, 2));
        adjust_oracle(true, 3, 2, adjusted_object(3, 4), adjusted_object(5, 6));
        adjust_oracle(true, 3, 2, adjusted_object(4, 3), adjusted_object(6, 5));
        adjust_oracle(true, 3, 2, adjusted_object(1, 4), adjusted_object(1, 6));
        adjust_oracle(true, 3, 2, adjusted_object(4, 1), adjusted_object(6, 1));
        adjust_oracle(true, 3, 2, adjusted_object(3, 3), adjusted_object(5, 5));
        adjust_oracle(true, 0, 1, adjusted_object(2147483646, 2147483647), adjusted_object(2147483647, 0));
        adjust_oracle(true, 0, 1, adjusted_object(2147483647, 2147483646), adjusted_object(0, 2147483647));
        adjust_oracle(true, 0, 1, adjusted_object(-2, 2147483647), adjusted_object(-2, 0));
        adjust_oracle(true, 0, 1, adjusted_object(std::numeric_limits<std::int32_t>::min(), -1),
                      adjusted_object(std::numeric_limits<std::int32_t>::min(), -1));
        adjust_oracle(true, 5998, 2, adjusted_object(5998, 5998), adjusted_object(6000, 6000), 5999);
        adjust_oracle(true, 5998, 2, adjusted_object(5997, 5998), adjusted_object(5997, 6000), 5999);
        adjust_oracle(true, 5998, 2, adjusted_object(5998, 5997), adjusted_object(6000, 5997), 5999);
        // F8/index3/N2 gives S3/E4. Matrix covers each original orientation,
        // equal-Y and already-correct-Y paths; only cases1/3 alter points.
        for (bool reversed : {false, true})
            for (auto ys : {std::pair{9, 2}, std::pair{2, 9}, std::pair{2, 2}}) {
                auto input = adjusted_object(reversed ? 7 : 6, reversed ? 6 : 7, ys.first, ys.second);
                auto expected = input;
                expected.common.frame0 = reversed ? 5 : 4;
                expected.common.frame1 = reversed ? 4 : 5;
                if (!reversed && ys.second < ys.first)
                    std::swap(expected.common.y0, expected.common.y1);
                if (reversed && ys.first < ys.second) {
                    std::swap(expected.common.x0, expected.common.x1);
                    std::swap(expected.common.y0, expected.common.y1);
                }
                adjust_oracle(false, 3, 2, input, expected);
                input = adjusted_object(reversed ? 4 : 1, reversed ? 1 : 4, ys.first, ys.second);
                expected = input;
                expected.common.frame0 = reversed ? 2 : 1;
                expected.common.frame1 = reversed ? 1 : 2;
                if (!reversed && ys.second < ys.first)
                    std::swap(expected.common.y0, expected.common.y1);
                if (reversed && ys.first < ys.second) {
                    std::swap(expected.common.x0, expected.common.x1);
                    std::swap(expected.common.y0, expected.common.y1);
                }
                adjust_oracle(false, 3, 2, input, expected);
            }
        adjust_oracle(false, 3, 2, adjusted_object(3, 7), adjusted_object(3, 5));
        adjust_oracle(false, 3, 2, adjusted_object(7, 3), adjusted_object(5, 3));
        adjust_oracle(false, 3, 2, adjusted_object(3, 4), std::nullopt);
        adjust_oracle(false, 3, 2, adjusted_object(4, 3), std::nullopt);
        adjust_oracle(false, 3, 2, adjusted_object(1, 7), adjusted_object(1, 5));
        adjust_oracle(false, 3, 2, adjusted_object(7, 1), adjusted_object(5, 1));
        adjust_oracle(false, 3, 2, adjusted_object(1, 50), adjusted_object(1, 5));
        adjust_oracle(false, 3, 2, adjusted_object(50, 1), adjusted_object(5, 1));
        adjust_oracle(false, 3, 2, adjusted_object(0, 2), adjusted_object(0, 2));
        // Native tail trap: one cell removed, but S6/E7 uses the capped raw
        // interval length2 and subtraction still uses raw N2 (or N99).
        adjust_oracle(false, 7, 2, adjusted_object(6, 6), std::nullopt);
        adjust_oracle(false, 7, 2, adjusted_object(7, 7), std::nullopt);
        adjust_oracle(false, 7, 2, adjusted_object(8, 9, 2, 9), adjusted_object(6, 7, 2, 9));
        adjust_oracle(false, 7, 2, adjusted_object(5, 8), adjusted_object(5, 6));
        adjust_oracle(false, 7, 2, adjusted_object(5, 7), adjusted_object(5, 5, 2, 9));
        adjust_oracle(false, 7, 99, adjusted_object(10, 11, 2, 9), adjusted_object(0, 0, 2, 9));
        adjust_oracle(false, 7, 99, adjusted_object(5, 10), adjusted_object(5, -89));
        auto adapter_source = adjust_source;
        adapter_source.general.current_frame = 0;
        ScoreDocument indexed_adapter(adapter_source);
        indexed_adapter.delete_frames(3, 2, true);
        check(indexed_adapter.data().objects == adjust_deleted && indexed_adapter.data().general.current_frame == 0,
              "explicit indexed adapter binds operation interval at3 while preserving differing live cursor0");
        indexed_adapter.undo();
        check(indexed_adapter.data().general.current_frame == 0,
              "indexed adapter Undo never restores operation index as cursor");
        auto append_model = decode_score_objects(adjust_before);
        append_model.motion[0].common.frame0 = 8;
        append_model.motion[0].common.frame1 = 9;
        auto append_source = adjust_source;
        append_source.objects = encode_score_objects(append_model, ScoreObjectsWriteMode::PreserveWire);
        ScoreDocument true_append(append_source);
        true_append.insert_frames(-1, 2, true);
        check(true_append.typed_objects().motion[0].common.frame0 == 10 &&
                  true_append.typed_objects().motion[0].common.frame1 == 11 &&
                  true_append.data().general.current_frame == 3,
              "adjusted minus-one append uses resolved gap while preserving live cursor");
        auto adjusted_both = both_source;
        adjusted_both.general.current_frame = 3;
        adjusted_both.sound_reference = ascii(":voice.wav");
        ScoreDocument adjusted_objects(adjusted_both);
        const auto second_before = adjusted_objects.typed_objects().pencils;
        adjusted_objects.insert_frames(3, 2, true);
        check(adjusted_objects.typed_objects().pencils == second_before &&
                  adjusted_objects.data().sound_reference == adjusted_both.sound_reference,
              "true insertion never changes Pencil points modes or sound binding");
        adjusted_objects.undo();
        adjusted_objects.delete_frames(3, 2, true);
        check(adjusted_objects.typed_objects().pencils == second_before &&
                  adjusted_objects.data().sound_reference == adjusted_both.sound_reference,
              "true deletion never runs General Pencil cleanup or sound lifecycle");
        ScoreDocument fixed_adjust_insert(adjust_source);
        fixed_adjust_insert.insert_frames(3, 2, true);
        const_cast<ScoreObjects&>(fixed_adjust_insert.typed_objects()).motion[1].common.field28 = 81;
        fixed_adjust_insert.undo();
        fixed_adjust_insert.redo();
        check(fixed_adjust_insert.typed_objects().motion[1].common.field28 == 81,
              "true insertion first Undo captures full poststyle once");
        const_cast<ScoreObjects&>(fixed_adjust_insert.typed_objects()).motion[1].common.field28 = 82;
        fixed_adjust_insert.undo();
        fixed_adjust_insert.redo();
        check(fixed_adjust_insert.typed_objects().motion[1].common.field28 == 81,
              "true insertion later Undo does not refresh fixed poststyle");
        ScoreDocument copied_adjust(inserted_adjust);
        copied_adjust.undo();
        check(copied_adjust.data().objects == adjust_before,
              "adjusted insert typed history survives copy construction");
        ScoreDocument moved_adjust(std::move(copied_adjust));
        moved_adjust.redo();
        check(moved_adjust.data().objects == adjust_inserted && !moved_adjust.modified(),
              "adjusted insert typed history survives move and saved revision");
        ScoreDocument assigned_adjust(adjust_source);
        assigned_adjust = deleted_adjust;
        assigned_adjust.undo();
        assigned_adjust.redo();
        check(assigned_adjust.data().objects == adjust_deleted && !assigned_adjust.modified(),
              "adjusted delete identities survive copy assignment and fixed post replay");
        for (bool insert : {false, true}) {
            ScoreDocument invalid_adjust(adjust_source);
            const auto state = invalid_adjust.state_generation();
            rejects(
                [&] {
                    if (insert)
                        invalid_adjust.insert_frames(3, std::size_t(std::numeric_limits<std::int32_t>::max()) + 1,
                                                     true);
                    else
                        invalid_adjust.delete_frames(3, std::numeric_limits<std::size_t>::max(), true);
                },
                "adjusted native request profile rejects nonpositive-int32 representation before capping");
            rejects(
                [&] {
                    if (insert)
                        invalid_adjust.insert_frames(3, 0, true);
                    else
                        invalid_adjust.delete_frames(3, 0, true);
                },
                "adjusted zero count rejects");
            rejects(
                [&] {
                    invalid_adjust.transact("nested adjusted frame", [&](auto&) {
                        if (insert)
                            invalid_adjust.insert_frames(3, 1, true);
                        else
                            invalid_adjust.delete_frames(3, 1, true);
                    });
                },
                "reentrant adjusted frame command rejects");
            check(invalid_adjust.data() == adjust_source && invalid_adjust.state_generation() == state &&
                      !invalid_adjust.can_undo() && !invalid_adjust.modified(),
                  "failed adjusted admission and nested edits are atomic");
        }
        ScoreDocument strict_adjust(nul_source);
        rejects([&] { strict_adjust.insert_frames(0, 1, true); },
                "semantic true insertion rejects opaque TextNUL profile while false remains allowed");
        check(strict_adjust.data() == nul_source && !strict_adjust.can_undo() && !strict_adjust.modified(),
              "true insertion strict projection rejection is atomic");
        {
            auto heavy_model = decode_score_objects(adjust_before);
            heavy_model.motion.resize(1);
            heavy_model.motion[0].common.frame0 = 3;
            heavy_model.motion[0].common.frame1 = 4;
            heavy_model.motion[0].common.suffix.resize((32u << 20) + 1, 0xa1);
            auto heavy_source = adjust_source;
            heavy_source.objects = encode_score_objects(heavy_model, ScoreObjectsWriteMode::PreserveWire);
            ScoreDocument limited_adjust(heavy_source);
            check(limited_adjust.insert_frames(3, 2, true), "large motion history insert");
            limited_adjust.undo();
            check(limited_adjust.data() == heavy_source, "large motion history undo");
        }
        {
            auto edge = adjust_source;
            edge.trailing.resize((1u << 20) - encode_score(edge).size() - 92);
            ScoreDocument adjusted_limit(std::move(edge));
            const auto original = encode_score(adjusted_limit.data());
            check(adjusted_limit.insert_frames(3, 2, true) && encode_score(adjusted_limit.data()).size() == (1u << 20),
                  "adjusted insertion admits expected wire size");
            adjusted_limit.undo();
            check(encode_score(adjusted_limit.data()) == original && !adjusted_limit.modified(),
                  "adjusted insertion Undo returns exact prestate after motion batch mirror");
            adjusted_limit.redo();
            check(adjusted_limit.data().objects == adjust_inserted, "adjusted insertion Redo remains serializable");
        }
        {
            auto edge = adjust_source;
            edge.trailing.resize((1u << 20) - encode_score(edge).size());
            ScoreDocument adjusted_limit(std::move(edge));
            check(adjusted_limit.delete_frames(3, 2, true) &&
                      encode_score(adjusted_limit.data()).size() == (1u << 20) - 138,
                  "adjusted deletion combines literal46-byte object removal and92-byte frame shrink");
            adjusted_limit.undo();
            check(adjusted_limit.data().objects == adjust_deleted_undo &&
                      encode_score(adjusted_limit.data()).size() == (1u << 20),
                  "adjusted deletion append Undo accounts effective objects with a trailing payload");
        }
        ScoreDocument stale_adjust(adjust_source);
        const auto adjusted_protected = temp.path / "adjust-protected.sxf";
        write_file_atomic(adjusted_protected, ascii("keep adjust"));
        rejects(
            [&] {
                stale_adjust.save(adjusted_protected, [&] {
                    stale_adjust.insert_frames(3, 2, true);
                    return false;
                });
            },
            "adjusted motion command rejects stale prepared save");
        check(stale_adjust.data().objects == adjust_inserted && read_file(adjusted_protected) == ascii("keep adjust") &&
                  stale_adjust.modified(),
              "stale save preserves accepted adjusted command and destination");
        stale_adjust.undo();
        check(stale_adjust.data() == adjust_source && !stale_adjust.modified(),
              "save callback adjusted command remains one undoable compound");
        std::cout << checks << " Score document checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
