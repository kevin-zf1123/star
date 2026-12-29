#include "support.hpp"
#include "retas/studio/project.hpp"
#include <nlohmann/json.hpp>
#include <iostream>

using namespace retas;
using namespace retas::studio;
using Json = nlohmann::json;
namespace {
std::optional<Assignment> at(Project& p, std::size_t frame) {
    require(p.sheet() && p.production(), "ATS source missing");
    return p.production()->assignment(p.sheet()->data(), p.encoding(), 0, frame);
}
void notes_and_voice() {
    auto p = Project::create(50, 60, 144, 10, true);
    auto data = p.sheet()->data();
    data.voice_stride = 9;
    for (auto& row : data.voice) {
        row.resize(9);
        row[7] = 37;
    }
    ScoreDocument s(data);
    auto original = s.data();
    std::array<Bytes, 2> words{ascii("VOICE1"), ascii("ON")};
    require(s.write_voice(1, words) && s.data().voice[2][7] == 37 && s.data().voice[2][2] == 0,
            "voice prefix or suffix damaged");
    require(!s.write_voice(1, words), "same voice created history");
    auto wrong = words;
    wrong[1].push_back(0);
    refused([&] { s.write_voice(1, wrong); }, "embedded NUL in voice");
    refused([&] { s.write_voice(s.data().voice.size() - 1, words); }, "voice overrun");
    require(s.data().voice[1][0] == 'V', "invalid voice was partially published");
    s.undo();
    require(s.data() == original, "voice undo kept hidden bytes");
    s.redo();
    ScoreMotionObject arrow;
    arrow.common = {1, 16, 0, 0, 1, 4, 1, 0, 20, 14, 0, {4, 7}};
    arrow.attributes = ScoreArrowAttributes{4, 2, 0x7491a7, {8, 9}};
    require(s.edit_motion({}, arrow), "insert arrow");
    ScoreMotionObject fade;
    fade.common = arrow.common;
    fade.common.kind_flags = 4;
    require(s.edit_motion({}, fade), "insert fade");
    auto order = s.typed_objects().motion;
    auto changed = arrow;
    changed.common.frame1 = 6;
    require(s.edit_motion(0, changed) && !s.edit_motion(0, changed), "replace motion");
    require(s.edit_motion(0, {}) && s.typed_objects().motion.front() == fade, "delete specific motion");
    s.undo();
    s.undo();
    require(s.typed_objects().motion == order, "motion order or attributes lost after undo");
    s.redo();
    s.redo();
    s.undo();
    auto moved = s.typed_objects().motion;
    require(moved[0] == changed && moved[1] == fade, "wrong motion restored");
    require(s.insert_frames(1, 2, true), "insert with annotations");
    s.undo();
    require(s.typed_objects().motion == moved, "structural edit lost annotations");
    auto recovered = decode_score(encode_score(s.data()));
    require(decode_score_objects(recovered.objects).motion == moved && recovered.voice == s.data().voice &&
                recovered.sound_reference == original.sound_reference,
            "SXF round trip");
    auto invalid = arrow;
    invalid.common.frame0 = -1;
    refused([&] { s.edit_motion(0, invalid); }, "negative camera frame");
    require(s.typed_objects().motion == moved, "rejected edit changed a camera cue");
}
void roundtrip(const fs::path& path) {
    Temporary output;
    auto bytes = read_file(path);
    auto json = Json::parse(bytes);
    auto p = Project::open(path);
    auto a = at(p, 0);
    require(a.has_value() && at(p, 1)->id == a->id, "held exposure identity");
    auto target = output.path / "changes.ats.json";
    auto people = p.production()->people();
    std::optional<std::string> person;
    if (!people.empty())
        person = people.front().id;
    const auto sheet = p.sheet()->data();
    p.export_assignment(target, 0, 1, a->id, person, !a->complete);
    require(!p.sheet()->can_undo() && p.sheet()->data() == sheet, "assignment changed the timing sheet");
    auto other = Project::open(target);
    auto updated = at(other, 0);
    require(updated && updated->id == a->id && updated->complete != a->complete && updated->assignee == person,
            "reopen assignment");
    require(read_file(path) == bytes, "ATS source was modified");
    for (auto& record : json["Layers"][0]["Drawings"])
        if (record["Key"] == a->id) {
            record["Value"]["Complete"] = !a->complete;
            record["Value"]["Assignee"] = person ? Json(*person) : Json(nullptr);
        }
    require(Json::parse(read_file(target)) == json, "unrelated ATS content changed");
    refused([&] { p.export_assignment(target, 0, 0, a->id, {}, false); }, "overwrote a previous copy");
    std::cout << "ATS OK  " << path.filename().string() << ", " << sheet.general.frame_count << " frames\n";
}
void board(const fs::path& file) {
    Temporary temp;
    const auto path = temp.path / file.filename();
    write_file_atomic(path, read_file(file));
    const auto ats = file.parent_path() / (file.stem().string() + ".ats.json");
    auto source = read_file(ats);
    auto work = temp.path / ats.filename();
    write_file_atomic(work, source);
    auto p = Project::open(path);
    require(p.production() != nullptr, "no production companion");
    auto list = p.production()->tasks(p.sheet()->data(), p.encoding());
    auto count = [&](auto find) { return std::ranges::count_if(list, find); };
    std::cout << "people " << p.production()->people().size() << ", drawings " << list.size() << ", matched "
              << count(&DrawingTask::matched) << ", assigned "
              << count([](auto& t) { return bool(t.drawing.assignee); }) << ", complete "
              << count([](auto& t) { return t.drawing.complete; }) << '\n';
    WorkEdits changed;
    auto expected = Json::parse(source);
    for (auto& t : list) {
        if (t.matched && !t.drawing.complete && t.drawing.assignee)
            changed.drawings.insert(t.drawing.id);
    }
    require(!changed.drawings.empty(), "no editable in-progress assignments");
    changed.complete = true;
    p.finish_production(p.save_production_async(changed).get());
    for (auto& layer : expected["Layers"])
        for (auto& d : layer["Drawings"])
            if (changed.drawings.contains(d["Key"].get<std::string>()))
                d["Value"]["Complete"] = true;
    require(Json::parse(read_file(work)) == expected && read_file(ats) == source, "batch changed unrelated records");
    auto after = Project::open(path);
    for (auto& task : after.production()->tasks(after.sheet()->data(), after.encoding()))
        if (changed.drawings.contains(task.drawing.id))
            require(task.drawing.complete, "missing completed drawing");
    std::cout << "Reopened " << changed.drawings.size() << " updated assignments in a temporary copy\n";
}
void assignments() {
    Temporary tmp;
    CutSpec spec;
    spec.width = 96;
    spec.height = 64;
    spec.drawings = 2;
    spec.hold = 2;
    spec.tracks = 2;
    auto p = Project::create_cut(spec);
    auto& s = *p.sheet();
    set_exposure(s, ScoreBank::Derived, 0, 6, {Mark::Drawing, "1"}, p.encoding());
    set_exposure(s, ScoreBank::Derived, 1, 2, {Mark::Drawing, "1"}, p.encoding());
    p.finish_cut(p.publish_cut(tmp.path / "C01", ScoreBank::Derived, true).get());
    auto before = read_file(p.sheet_path());
    WorkEdits change;
    change.person = Person{Production::new_id(), "青", "#1357DB"};
    p.finish_production(p.save_production_async(change).get());
    auto path = p.production_path();
    require(path == p.root() / "C01.ats.json" && p.production()->people().size() == 1, "native companion not attached");
    auto list = p.production()->tasks(s.data(), p.encoding());
    require(list.size() == 3 && list[0].uses == 2 && list[0].first == 0 && list[2].track == 1 &&
                list[2].drawing.id != list[0].drawing.id,
            "repeated exposure and duplicate number on another track");
    auto user = change.person->id;
    change = {};
    change.drawings = {list[0].drawing.id, list[2].drawing.id};
    change.assignee = user;
    change.complete = true;
    p.finish_production(p.save_production_async(change).get());
    require(at(p, 0)->assignee == user && at(p, 6)->complete && !at(p, 2)->complete &&
                read_file(p.sheet_path()) == before && !p.modified(),
            "assignment changed timing or edited only one of the holds");
    WorkEdits remove;
    remove.remove_person = user;
    refused([&] { (void)p.save_production_async(remove).get(); }, "assigned person removed");
    change.assignee = "";
    change.complete.reset();
    p.finish_production(p.save_production_async(change).get());
    require(!at(p, 0)->assignee && at(p, 6)->complete, "clearing assignee reset progress");
    p.finish_production(p.save_production_async(remove).get());
    require(p.production()->people().empty(), "unused person not removed");
    auto copy = Json::parse(read_file(path));
    copy["Layers"][0]["Drawings"][0]["Value"]["Locked"] = true;
    copy["ProducerExtension"] = {{"custom", true}};
    write_file_atomic(path, ascii(copy.dump()));
    auto externally_changed = read_file(path);
    refused([&] { (void)p.save_production_async(change).get(); }, "stale ATS overwrote another user's update");
    require(read_file(path) == externally_changed, "ATS conflict modified the user's file");
    p.attach_production(path);
    change.complete = false;
    p.finish_production(p.save_production_async(change).get());
    require(at(p, 0)->locked && !at(p, 0)->complete, "number locks must not prevent status changes");
    copy["Layers"][0]["Drawings"][0]["Value"]["Complete"] = false;
    copy["Layers"][1]["Drawings"][0]["Value"]["Complete"] = false;
    require(Json::parse(read_file(path)) == copy, "assignment changed locked numbers or unrelated fields");
    set_exposure(s, ScoreBank::Derived, 0, 0, {Mark::Blank, {}}, p.encoding());
    list = p.production()->tasks(s.data(), p.encoding());
    require(list[0].first == 6 && list[0].matched, "an earlier retime hid the remaining valid use");
    set_exposure(s, ScoreBank::Derived, 1, 2, {Mark::Blank, {}}, p.encoding());
    change.drawings = {list[2].drawing.id};
    refused([&] { (void)p.save_production_async(change).get(); }, "retimed assignment remained writable");
    p.finish_production(p.save_production_async({}, tmp.path / "work.ats.json").get());
    require(Json::parse(read_file(tmp.path / "work.ats.json")) == copy, "copy lost unknown project fields");
}
void roles_and_references() {
    Temporary tmp;
    auto path = tmp.path / "status.ats.json";
    auto root = Json::parse(R"({
        "Version":1,"Name":"Status","Fps":24,"Frames":12,"Note":"修正 A","Author":"担当",
        "People":[{"Id":"p","Name":"青","Color":"#12abef"}],
        "Layers":[{"Name":"A","NativeLayerName":"A_orig","OriginalFolder":"Keys/A",
          "Genga":[{"Key":0,"Value":"10"},{"Key":6,"Value":"○"},{"Key":9,"Value":"3'"}],
          "Douga":[{"Key":0,"Value":"10"},{"Key":1,"Value":"|"},{"Key":2,"Value":"10"},
                   {"Key":3,"Value":"×"},{"Key":4,"Value":"10"},{"Key":6,"Value":"2"},
                   {"Key":7,"Value":"11"},{"Key":9,"Value":"3'"}],
          "DrawingAt":[{"Key":0,"Value":"a"},{"Key":2,"Value":"a"},{"Key":4,"Value":"a"},
                       {"Key":6,"Value":"b"},{"Key":7,"Value":"u"},{"Key":9,"Value":"c"}],
          "Drawings":[{"Key":"a","Value":{"Id":"a","Label":"10","NativeLabel":"A10","Assignee":"p","Origin":"genga:1","Complete":true}},
                      {"Key":"b","Value":{"Id":"b","Label":"2","Assignee":"p","Complete":false}},
                      {"Key":"u","Value":{"Id":"u","Label":"11","Assignee":null,"Complete":false}},
                      {"Key":"c","Value":{"Id":"c","Label":"3'","Assignee":null,"Complete":false}}],
          "ReferenceByOriginalNumber":[{"Key":"1","Value":["rough/A"]},{"Key":"3'","Value":["Keys/A","Keys/B/3.png","Keys/A"]}],
          "ReferenceByAnimationId":[{"Key":"a","Value":["参考图/一部","D:\\project\\Keys\\A"]}],"Other":[1,2,3]}]})");
    write_file_atomic(path, ascii(root.dump()));
    auto p = Project::open(path);
    auto& model = *p.production();
    auto work = model.tasks(p.sheet()->data(), p.encoding());
    require(work.size() == 4 && work[0].drawing.id == "b" && work[1].drawing.id == "c" && work[2].drawing.id == "a" &&
                work[3].drawing.id == "u",
            "number and redraw ordering");
    require(work[0].role == DrawingRole::Inbetween && work[1].role == DrawingRole::Key &&
                work[2].role == DrawingRole::Key && work[3].role == DrawingRole::Unclassified && work[1].redraw &&
                work[2].sources == std::set<std::string>{"1", "10"},
            "original source classification");
    require(work[2].starts == std::vector<std::size_t>{0, 4} && work[2].uses == 2 &&
                model.original_numbers(0, "a") == std::vector<std::string>{"1", "10"} &&
                model.original_numbers(0, "c") == std::vector<std::string>{"3'"} &&
                model.original_source(0, "a", "1").number == "10" &&
                model.original_source(0, "a", "1").sources ==
                    std::vector<std::string>{"参考图/一部", "D:\\project\\Keys\\A"} &&
                model.original_source(0, "c", "3'").sources == std::vector<std::string>{"Keys/A", "Keys/B/3.png"} &&
                model.native_track(0) == "A_orig" && model.original_folder(0) == "Keys/A",
            "exposure runs and explicit references");
    work.push_back(work[2]);
    auto report = WorkReport::make(work);
    const auto& total = report.totals;
    require(report.tracks.size() == 1 && total.total() == 4 && total.keys == 2 && total.between == 1 &&
                total.unknown == 1 && total.redraw == 1 && total.unassigned == 2 && total.finished == 1 &&
                report.tracks.front().assignments.at("p") == std::vector<std::string>{"2", "10"},
            "statistics double-counted a repeated exposure");
    const std::vector<std::string> labels{"6", "4", "2", "1", "3'", "7", "7A", "5", "10"};
    require(WorkReport::ranges(labels) == "1–2, 3', 4–7, 7A, 10", "assignment ranges merged a redraw or letter");
    require(model.note() == "修正 A" && model.author() == "担当", "production header");
    WorkEdits edit;
    edit.note = "OK\n要確認";
    edit.mouth_layers[0] = true;
    p.finish_production(p.save_production_async(edit).get());
    root["Note"] = *edit.note;
    root["Layers"][0]["MouthLayer"] = true;
    auto q = Project::open(path);
    require(q.production()->note() == *edit.note && q.production()->transfer_hints(0).mouth &&
                Json::parse(read_file(path)) == root,
            "notes or mouth edits replaced assignment metadata");
}
void original_sources() {
    Temporary temp;
    auto p = Project::create(48, 48, 144, 1);
    const auto bytes = encode_cel(p.active().document->data);
    for (auto path : {"Key Animation/A/A_0001.dga", "Key Animation/A/alternate.dga", "Key Animation/B/B0001.dga",
                      "Key Animation/reference/A0007.dga", "Key Animation/reference/other/A7.dga",
                      "Inbetween/A/A0007.dga", "Inbetween/A/A0008.dga", "Inbetween/A/A0009.dga"}) {
        const auto output = temp.path / path;
        fs::create_directories(output.parent_path());
        write_file_atomic(output, bytes);
    }
    const auto path = temp.path / "relocated.ats.json";
    auto root = Json::parse(R"({
        "Version":1,"Name":"Link","Frames":8,"Fps":24,"People":[],
        "Layers":[{"Name":"Tint","NativeLayerName":"A",
          "Genga":[{"Key":0,"Value":"1"},{"Key":2,"Value":"○"},{"Key":4,"Value":"1'"},{"Key":6,"Value":"2"}],
          "Douga":[{"Key":0,"Value":"7"},{"Key":2,"Value":"8"},{"Key":4,"Value":"9"},{"Key":6,"Value":"7"}],
          "DrawingAt":[{"Key":0,"Value":"blue"},{"Key":2,"Value":"green"},{"Key":4,"Value":"red"},{"Key":6,"Value":"blue"}],
          "Drawings":[{"Key":"blue","Value":{"Id":"blue","Label":"7","Assignee":null,"Complete":false}},
                      {"Key":"green","Value":{"Id":"green","Label":"8","Assignee":null,"Complete":false}},
                      {"Key":"red","Value":{"Id":"red","Label":"9","Assignee":null,"Complete":false}}],
          "References":[{"Key":"1","Value":"D:\\old\\card\\Key Animation\\A\\alternate.dga"}],
          "ReferenceByAnimationId":[{"Key":"blue","Value":["Key Animation/reference/A0007.dga"]}],
          "ReferenceByOriginalNumber":[{"Key":"2","Value":["Key Animation/B"]}]}]})");
    write_file_atomic(path, ascii(root.dump()));
    auto card = Project::open(path);
    auto get = [&](std::string_view name) {
        auto list = card.drawings();
        auto it = std::ranges::find_if(
            list, [&](auto& d) { return d.document->path.lexically_relative(card.root()) == fs::path(name); });
        if (it == list.end())
            throw std::runtime_error("expected original not admitted");
        return it->id;
    };
    auto reference = get("Key Animation/reference/A0007.dga");
    auto alternate = get("Key Animation/A/alternate.dga");
    auto animation = get("Inbetween/A/A0007.dga");
    require(card.seek(ScoreBank::Derived, 0, 1) && card.active_id() == animation &&
                card.locate(animation, ScoreBank::Derived)->frame == 0,
            "display label did not resolve native track");
    require(card.original_at(0, 1).id == reference && card.original_at(0, 7).id == reference &&
                card.original_at(0, 3).status == OriginalStatus::NoKey && card.original_at(0, 4).id == alternate,
            "animation file binding, held frame, or relocated manual path");
    card.follow_original(true);
    auto kept = *card.reference_info(reference, ReferenceScope::Drawing);
    kept.pose.x = 9;
    kept.opacity = 42;
    card.configure_reference(kept);
    card.reference(std::array{alternate}, ReferenceScope::Drawing);
    auto& source = root["Layers"][0]["ReferenceByAnimationId"][0]["Value"];
    auto refresh = [&] {
        write_file_atomic(path, ascii(root.dump()));
        card.attach_production(path);
        card.seek(ScoreBank::Derived, 0, 1);
    };
    source = Json::array({"Key Animation/reference"});
    refresh();
    require(card.original_at(0, 1).status == OriginalStatus::Multiple &&
                card.reference_info(reference, ReferenceScope::Drawing) == kept &&
                card.reference_info(alternate, ReferenceScope::Drawing).has_value(),
            "ambiguous source discarded a light-table entry");
    source = Json::array({"../reference", "missing/other"});
    refresh();
    require(card.original_at(0, 0).status == OriginalStatus::NotFound &&
                card.reference_info(reference, ReferenceScope::Drawing) == kept,
            "missing source fell back to the wrong department");
    source = Json::array({"Key Animation/reference/other"});
    refresh();
    kept.id = get("Key Animation/reference/other/A7.dga");
    require(card.reference_info(kept.id, ReferenceScope::Drawing) == kept &&
                !card.reference_info(reference, ReferenceScope::Drawing) &&
                card.reference_info(alternate, ReferenceScope::Drawing).has_value(),
            "source change lost alignment or changed a manual entry");
    source = Json::array({" "});
    refused([&] { Production::read(ascii(root.dump())); }, "blank reference path");
}
void production_track_structure() {
    Temporary tmp;
    constexpr auto bank = ScoreBank::Derived;
    for (const auto& target : {"Production", "Production.star"}) {
        CutSpec spec;
        spec.width = 72;
        spec.height = 64;
        spec.drawings = 2;
        spec.hold = 2;
        spec.tracks = 1;
        auto p = Project::create_cut(spec);
        auto output = tmp.path / target;
        set_exposure(*p.sheet(), bank, 0, 6, {Mark::Drawing, "1"}, p.encoding());
        p.finish_cut(p.publish_cut(output, bank, true).get());
        WorkEdits edit;
        edit.person = Person{Production::new_id(), "青", "#123456"};
        const auto user = edit.person->id;
        p.finish_production(p.save_production_async(edit).get());
        const auto first = at(p, 0)->id, second = at(p, 2)->id;
        const auto project = p.production()->project_id();
        edit = {};
        edit.drawings = {first};
        edit.assignee = user;
        edit.complete = true;
        p.finish_production(p.save_production_async(edit).get());
        const auto published = read_file(p.production_path());
        require(p.rename_track(bank, 0, "动画 A") && p.add_track(bank, "道具") == 1 && at(p, 6)->id == first &&
                    at(p, 0)->complete && at(p, 0)->assignee == user && read_file(p.production_path()) == published,
                "pending track edits lost ATS identity or wrote before saving");
        require(p.replay_timing(false) && p.replay_timing(false) && p.production()->original() == published &&
                    p.replay_timing(true) && p.replay_timing(true) && at(p, 0)->id == first,
                "track undo/redo did not retain the original ATS");
        edit = {};
        edit.changes[second].assignee = user;
        p.finish_production(p.save_production_async(edit).get());
        require(at(p, 2)->assignee == user && at(p, 0)->complete &&
                    Json::parse(read_file(p.production_path())).at("Layers").size() == 1,
                "a task-only update published the uncommitted sheet");
        if (!p.packed()) {
            auto latest = Json::parse(read_file(p.production_path()));
            auto wrong = latest;
            wrong["ProjectId"] = Production::new_id();
            write_file_atomic(p.production_path(), ascii(wrong.dump()));
            refused([&] { (void)p.publish_cut(output, bank, true).get(); }, "overwrote another ATS project");
            require(fs::exists(output / "Inbetween" / "A") && Json::parse(read_file(p.production_path())) == wrong,
                    "mismatched project partially published the rename");
            auto& layer = latest["Layers"][0];
            layer["StudioExtension"] = 799;
            for (auto& item : layer["Drawings"])
                if (item["Key"] == second)
                    item["Value"]["Complete"] = true;
            latest["Note"] = "peer update";
            write_file_atomic(p.production_path(), ascii(latest.dump()));
        }
        p.finish_cut(p.publish_cut(output, bank, true).get());
        auto q = Project::open(output);
        require(q.production() && q.production()->project_id() == project && q.production()->people().size() == 1 &&
                    q.production()->people().front().id == user && at(q, 0)->id == first && at(q, 6)->id == first &&
                    at(q, 0)->complete && at(q, 6)->assignee == user && at(q, 2)->id == second &&
                    at(q, 2)->assignee == user && q.resolve(bank, 0, 0) && q.track_title(bank, 1) == "道具",
                "named tracks detached people, assignments or exposures from ATS");
        auto json = Json::parse(read_file(q.production_path()));
        require(json.at("Layers").size() == 2 && json["Layers"][0]["Name"] == "动画 A" &&
                    json["Layers"][1]["Name"] == "道具" && json["Layers"][1]["Drawings"].empty(),
                "ATS did not receive the new structure");
        if (!q.packed())
            require(json["Layers"][0]["StudioExtension"] == 799 && q.production()->note() == "peer update" &&
                        at(q, 2)->complete && at(p, 2)->complete,
                    "track save lost a concurrent completion or extension");
        require(p.replay_timing(false) && p.replay_timing(false) && at(p, 0)->id == first &&
                    at(p, 2)->complete == !p.packed(),
                "undoing a published rename reverted a task update");
        p.finish_cut(p.publish_cut(output, bank, true).get());
        auto undone = Project::open(output);
        require(undone.timeline_tracks() == 1 && undone.track_title(bank, 0) == "A" && at(undone, 0)->id == first &&
                    at(undone, 0)->complete,
                "undo did not synchronize the ATS structure");
    }
}
void clip_track_tasks() {
    Temporary tmp;
    constexpr auto bank = ScoreBank::Derived;
    CutSpec spec;
    spec.width = 72;
    spec.height = 64;
    spec.frames = 12;
    spec.drawings = 2;
    spec.hold = 2;
    spec.tracks = 1;
    auto source = Project::create_cut(spec);
    const auto file = tmp.path / "shared.clip";
    (void)source.publish_clip(file, bank, false).get();
    auto p = Project::open(file);
    WorkEdits edit;
    edit.person = Person{Production::new_id(), "Second key", "#012345"};
    const auto user = edit.person->id;
    p.finish_production(p.save_production_async(edit).get());
    const auto first = at(p, 0)->id;
    edit = {};
    edit.drawings.insert(first);
    edit.assignee = user;
    edit.complete = true;
    p.finish_production(p.save_production_async(edit).get());
    const auto published = read_file(p.production_path());
    auto before = read_file(file);
    require(p.rename_track(bank, 0, "作监 修正") && p.add_track(bank, "原画") == 1 && at(p, 0)->id == first &&
                at(p, 0)->complete,
            "pending CLIP task lookup used stale track names");
    auto conflicting = Json::parse(published);
    conflicting["Layers"][0]["Name"] = "Another edit";
    write_file_atomic(p.production_path(), ascii(conflicting.dump()));
    refused([&] { (void)p.publish_clip(file, bank, true).get(); }, "CLIP accepted a conflicting ATS rename");
    require(read_file(file) == before, "changed CLIP before detecting an ATS conflict");
    write_file_atomic(p.production_path(), published);
    p.finish_cut(p.publish_clip(file, bank, true).get());
    auto reopened = Project::open(file);
    require(reopened.production() && reopened.track_title(bank, 0) == "作监 修正" &&
                reopened.track_title(bank, 1) == "原画" && at(reopened, 0)->id == first &&
                at(reopened, 0)->assignee == user && at(reopened, 0)->complete && reopened.resolve(bank, 0, 0),
            "CLIP and its ATS did not reopen with the same named tracks and tasks");
    const auto standalone = tmp.path / "separate.ats.json";
    write_file_atomic(standalone, published);
    auto ats = Project::open(standalone);
    require(ats.rename_track(bank, 0, "原画") && ats.add_track(bank, "清稿") == 1, "editing an ATS sheet failed");
    ats.finish_cut(ats.publish_cut(standalone, bank, true).get());
    auto saved = Project::open(standalone);
    require(saved.track_title(bank, 0) == "原画" && saved.track_title(bank, 1) == "清稿" && at(saved, 0)->id == first &&
                at(saved, 0)->assignee == user && at(saved, 0)->complete,
            "ATS-only save lost work data");
}
void packed_production() {
    Temporary tmp;
    CutSpec spec;
    spec.width = 72;
    spec.height = 64;
    spec.drawings = 2;
    spec.hold = 2;
    spec.tracks = 1;
    auto p = Project::create_cut(spec);
    auto dest = tmp.path / "tasks.star";
    p.finish_cut(p.publish_cut(dest, ScoreBank::Derived, true).get());
    WorkEdits edits;
    edits.person = Person{Production::new_id(), "青", "#123456"};
    edits.note = "第一輪";
    p.finish_production(p.save_production_async(edits).get());
    auto user = edits.person->id;
    edits = {};
    edits.assignee = user;
    edits.drawings = {at(p, 0)->id};
    edits.complete = true;
    p.finish_production(p.save_production_async(edits).get());
    auto q = Project::open(dest);
    require(at(q, 0)->assignee == user && at(q, 0)->complete && !at(q, 2)->complete &&
                q.production()->note() == "第一輪",
            "packed assignment writeback incomplete");
    require(std::distance(fs::directory_iterator(tmp.path), fs::directory_iterator{}) == 1,
            "assignment leaked next to package");
}
void native_conflicts() {
    Temporary tmp;
    auto seed = Project::create(96, 64, 144, 3);
    seed.save_sheet(tmp.path / "cut.sxf");
    auto shelf = tmp.path / "cut.ats.json";
    auto file = tmp.path / "export.sxf";
    const auto previous = read_file(tmp.path / "cut.sxf");
    auto source = Json::parse(Production::from_sheet(seed.sheet()->data(), seed.encoding(), "cut").original());
    auto& layer = source["Layers"][0];
    auto& rows = layer["Drawings"];
    rows[1]["Value"]["Label"] = "1";
    layer["Douga"][1]["Value"] = "1";
    write_file_atomic(shelf, ascii(source.dump()));
    auto p = Project::open(shelf);
    require(p.production()->ambiguous() && at(p, 0)->id != at(p, 1)->id &&
                p.original_at(0, 1).status == OriginalStatus::DuplicateNumber,
            "same-label assignment identities were lost");
    refused([&] { p.save_sheet(file); }, "wrote a lossy duplicate-number sheet");
    WorkEdits edited;
    edited.complete = true;
    edited.drawings.insert(at(p, 1)->id);
    p.finish_production(p.save_production_async(edited).get());
    require(at(p, 1)->complete && !at(p, 0)->complete && !fs::exists(file), "ATS-only status changed a sibling");
    auto q = Project::open(tmp.path / "cut.sxf");
    q.save_sheet(file);
    require(Project::open(file).sheet()->data() == q.sheet()->data(), "stale sidecar prevented a valid export");
    rows[1]["Value"]["Label"] = "2";
    layer["Douga"][1]["Value"] = "2";
    rows[1]["Value"]["Locked"] = true;
    rows[1]["Value"]["NativeLabel"] = "9";
    write_file_atomic(shelf, ascii(source.dump()));
    q.attach_production(shelf);
    refused([&] { q.save_sheet(q.sheet_path()); }, "overwrote native registration with a renamed locked number");
    require(read_file(q.sheet_path()) == previous, "failed sheet save modified source");
}
void synthetic() {
    Temporary tmp;
    const auto source = tmp.path / "cut.ats.json";
    auto doc = Json::parse(R"({"Version":1,"Name":"Cut","Frames":6,"Fps":24,
        "People":[{"Id":"p","Name":"林","Color":"#B0dacf"}],
        "NativeRelativePath":"../never-open.sxf","Native":{"opaque":true},"External":[5,7],
        "Layers":[{"Name":"A","Genga":[{"Key":0,"Value":"7"},{"Key":2,"Value":"○"}],
          "Douga":[{"Key":0,"Value":"1"},{"Key":1,"Value":"|"},{"Key":2,"Value":"×"},{"Key":4,"Value":"1"},{"Key":5,"Value":"●"}],
          "DrawingAt":[{"Key":0,"Value":"d"},{"Key":4,"Value":"d"}],
          "Drawings":[{"Key":"d","Value":{"Id":"d","Label":"1","Assignee":null,"Complete":false,"Locked":true}}],
          "SplitSegments":[],"References":[]} ]})");
    write_file_atomic(source, ascii(doc.dump()));
    roundtrip(source);
    auto p = Project::open(source);
    require(at(p, 0)->locked && !at(p, 2) && !at(p, 3) && at(p, 4)->id == "d" && at(p, 5)->id == "d",
            "ATS blank, inbetween and explicit reuse");
    require(held_label(p.sheet()->data(), ScoreBank::Primary, 0, 3, p.encoding()) == "7", "original column");
    auto sxf = tmp.path / "cut.sxf";
    p.save_sheet(sxf);
    auto q = Project::open(sxf);
    require(q.production() && at(q, 1)->id == "d", "same-stem companion");
    auto rejected = tmp.path / "rejected.ats.json";
    refused([&] { q.export_assignment(rejected, 0, 1, "d", "invalid", true); }, "unknown assignee");
    set_exposure(*q.sheet(), ScoreBank::Derived, 0, 0, {Mark::Drawing, "8"}, q.encoding());
    require(!at(q, 1) && at(q, 4)->id == "d", "stale binding after exposure edit");
    refused([&] { q.export_assignment(rejected, 0, 1, "d", {}, true); }, "wrong exposure");
    require(!fs::exists(rejected), "unexpected publication");
    q.sheet()->undo();
    require(at(q, 1)->id == "d", "undo restored ATS binding");
    auto report = q.exposure_report();
    require(report.numbered == 3 && report.resolved == 0 && report.missing.size() == 2 &&
                report.missing.back().occurrences == 2,
            "report groups repeated missing exposures");
    auto wrong = doc;
    wrong["Layers"][0]["DrawingAt"][0]["Value"] = "other";
    refused([&] { Production::read(ascii(wrong.dump())); }, "unknown ID");
    wrong = doc;
    wrong["Frames"] = 7;
    write_file_atomic(source, ascii(wrong.dump()));
    auto mismatched = Project::open(sxf);
    require(mismatched.sheet() && !mismatched.production() && !mismatched.production_notice().empty(),
            "mismatched ATS affected native project");
    write_file_atomic(source, ascii("{"));
    auto corrupt = Project::open(sxf);
    require(corrupt.sheet() && !corrupt.production() && !corrupt.production_notice().empty(), "bad ATS blocked SXF");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        notes_and_voice();
        synthetic();
        assignments();
        roles_and_references();
        packed_production();
        production_track_structure();
        clip_track_tasks();
        native_conflicts();
        original_sources();
        if (argc == 3 && std::string_view(argv[1]) == "--board") {
            board(argv[2]);
            return 0;
        }
        for (int i = 1; i < argc; ++i)
            roundtrip(argv[i]);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
