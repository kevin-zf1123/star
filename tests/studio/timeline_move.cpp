#include "retas/studio/motion.hpp"
#include "retas/studio/session.hpp"
#include "retas/cel_folder.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../../src/studio/project/mask_links.hpp"
#include "support.hpp"
#include <algorithm>
#include <iostream>
using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto ib = ScoreBank::Derived;
Project test_cut() {
    CutSpec spec;
    spec.tracks = 2;
    spec.frames = 36;
    spec.drawings = 5;
    spec.hold = 2;
    spec.width = 120;
    spec.height = 80;
    auto p = Project::create_cut(spec);
    p.add_drawing(ib, 1, 0, "1", true);
    p.add_drawing(ib, 1, 2, "2", true);
    p.add_drawing(ib, 1, 4, "4", true);
    p.mark_blank(ib, 1, 6);
    p.mark_blank(ib, 0, 10);
    p.seek(ib, 0, 4);
    const VectorBrushStrokeSample path[]{{{10, 10}, .6}, {{23, 44}, 1.}, {{100, 23}, .5}};
    require(p.stroke(p.key(p.active_id()), {}, 0xffff000000000000ull, path), "draw source");
    return p;
}
void mark(Project& p, std::size_t r, std::size_t f, std::string name) {
    set_exposure(*p.sheet(), ib, r, f, {Mark::Drawing, name}, p.encoding());
}
void quick_drafts(const fs::path& dest) {
    auto p = test_cut();
    const auto row = p.timeline_tracks();
    const auto original = p.resolve(ib, 0, 4);
    const auto count = p.drawings().size();
    const auto sheet = p.sheet()->data().derived_layers.at(0).cells;
    auto id = p.new_draft(row, 4, "Sketch");
    require(p.displayed(ib, row, 4) == id && !p.displayed(ib, row, 3) && !p.displayed(ib, row, 5) && p.draft_only(id) &&
                p.drawing(id).document->data.dga && p.drawing(id).document->data.base.width() == 120 &&
                p.drawings().size() == count + 1,
            "one-frame draft must be editable and match the cut");
    refused([&] { p.new_draft(row, 4, ""); }, "existing draft overwritten");
    require(p.replay_timing(false) && p.timeline_tracks() == row && p.drawings().size() == count,
            "undo left a partial draft");
    require(p.replay_timing(true) && p.displayed(ib, row, 4) == id, "redo lost the draft identity");
    auto other = p.new_draft(row, 3, "");
    require(other != id && p.displayed(ib, row, 4) == id && p.displayed(ib, row, 3) == other,
            "creating a draft just before an existing key replaced it");
    p.lock_track(ib, row, true);
    refused([&] { p.new_draft(row, 6, ""); }, "locked draft edited");
    p.lock_track(ib, row, false);
    p.lock_sheet(true);
    refused([&] { p.new_draft(row + 1, 6, "Second"); }, "created a draft on a locked sheet");
    p.lock_sheet(false);
    auto second = p.new_draft(row + 1, 35, "Second");
    require(p.displayed(ib, row + 1, 35) == second && p.resolve(ib, 0, 4) == original &&
                p.sheet()->data().derived_layers.at(0).cells == sheet,
            "draft changed formal timing");
    p.activate(id);
    const VectorBrushStrokeSample path[]{{{2, 4}, .7}, {{33, 12}, 1}};
    require(p.stroke(p.key(id), {}, 0xffff000000000000ull, path), "draft does not accept pen input");
    p.finish_cut(p.publish_cut(dest, ib, true).get());
    auto disk = Project::open(dest);
    require(disk.timeline_tracks() == row + 2 && disk.displayed(ib, row, 4) && disk.displayed(ib, row + 1, 35) &&
                disk.displayed(ib, row, 3) != disk.displayed(ib, row, 4) && !disk.displayed(ib, row, 5) &&
                disk.draft_only(*disk.displayed(ib, row, 4)) && disk.resolve(ib, 0, 4),
            "drafts failed to round-trip");
    disk.new_draft(row, 6, "");
    disk.finish_cut(disk.publish_cut(dest, ib, true).get());
    auto edited = Project::open(dest);
    require(edited.displayed(ib, row, 6) && !edited.displayed(ib, row, 7) && edited.displayed(ib, row, 4),
            "in-place draft publication failed");
}
void transfer(const fs::path& dest) {
    auto cut = test_cut();
    mark(cut, 0, 16, "3");
    cut.mark_blank(ib, 0, 18);
    cut.finish_cut(cut.publish_cut(dest, ib, true).get());
    auto send = [&](Project& p) { p.finish_cut(p.publish_cut(p.source_path(), ib, true).get()); };
    auto p = Project::open(dest);
    auto three = *p.resolve(ib, 0, 4);
    auto four = *p.resolve(ib, 0, 6);
    auto path3 = p.drawing(three).document->path;
    auto path4 = p.drawing(four).document->path;
    auto history = p.sheet()->data().derived_layers;
    auto plan = p.plan_move(ib, {{0, 4}, {0, 5}, {0, 6}}, {0, 5}, {1, 11}, false);
    require(!plan.overwrite && plan.spans.size() == 2 && plan.spans[1].count == 2, "group adjacent holds");
    require(p.move_films(plan) && p.pending_relocations(), "schedule move");
    auto copy = *p.resolve(ib, 1, 10);
    require(copy != three && p.drawing(copy).document != p.drawing(three).document && p.resolve(ib, 0, 16) == three &&
                !p.resolve(ib, 0, 4) && !p.resolve(ib, 0, 7) && p.drawing(copy).number == "3" &&
                p.drawing(copy).name == "B3.dga" && p.resolve(ib, 1, 12) == four && p.drawing(four).number == "5" &&
                !p.resolve(ib, 1, 14),
            "fill holes 3 and 5, duplicate only still-used artwork");
    require(p.replay_timing(false) && p.sheet()->data().derived_layers == history && p.resolve(ib, 0, 6) == four &&
                p.drawings().size() == 8 && p.drawing(four).name == "A4.dga",
            "move undo");
    require(p.replay_timing(true) && p.resolve(ib, 1, 10) == copy, "move redo lost identity");
    send(p);
    require(!p.pending_relocations() && !p.modified() && fs::is_regular_file(path3) && !fs::exists(path4) &&
                p.drawing(four).document->path.filename() == "B5.dga",
            "publication did not move file");
    {
        auto disk = Project::open(dest);
        require(!disk.resolve(ib, 0, 7) && !disk.resolve(ib, 1, 14) && disk.resolve(ib, 0, 17) &&
                    disk.resolve(ib, 1, 10) && disk.resolve(ib, 1, 12) && disk.drawings().size() == 9,
                "saved timing");
        auto d = disk.drawing(*disk.resolve(ib, 1, 10));
        require(!vector_line_plane_references(*d.document->data.active_plane()).empty(), "copy lost graph");
    }
    require(p.replay_timing(false) && p.pending_relocations(), "undo across save");
    send(p);
    auto undone = Project::open(dest);
    require(undone.drawings().size() == 8 && undone.resolve(ib, 0, 6) && !undone.resolve(ib, 1, 10) &&
                undone.sheet()->data().derived_layers == history && fs::is_regular_file(path4),
            "reopened undo retained copied film or lost original");
    require(p.replay_timing(true), "redo after save");
    auto checkpoint = SessionArchive::save(p, {}, dest.parent_path() / "recent.msgpack", true).get();
    if (!checkpoint.error.empty())
        throw std::runtime_error(checkpoint.error);
    require(SessionArchive::finish(p, checkpoint) && !p.pending_relocations(), "step-save redo");
    auto again = Project::open(dest);
    require(again.drawings().size() == 9 && again.resolve(ib, 1, 10) && !again.resolve(ib, 0, 7),
            "redo after publish lost file");
    auto recent = SessionArchive::read(dest.parent_path() / "recent.msgpack");
    require(!recent.external_change && recent.project.resolve(ib, 1, 12).has_value(),
            "reopened relocation reported a conflict");
}

void drafts(const fs::path& dest) {
    auto p = test_cut();
    auto id = *p.resolve(ib, 0, 4);
    p.finish_cut(p.publish_cut(dest, ib, true).get());
    auto r = p.add_draft("Sketch");
    require(r == 2 && !p.sheet()->modified() && p.light_modified(), "draft polluted sheet");
    auto plan = p.plan_move(ib, {}, {0, 4}, {r, 10}, false);
    p.lock_track(ib, r, true);
    refused([&] { p.move_films(plan); }, "stale plan changed a locked draft");
    p.lock_track(ib, r, false);
    require(p.move_films(p.plan_move(ib, {}, {0, 4}, {r, 10}, false)) && p.draft_only(id) && p.timeline_tracks() == 3 &&
                p.sheet()->data().derived_layers.size() == 2 && !p.resolve(ib, 0, 4) && p.displayed(ib, r, 10) == id &&
                !p.displayed(ib, r, 12),
            "draft move");
    MotionTrack tracks[]{{ib, 0}, {ib, r}};
    auto display = MotionPlan::capture(p, tracks, 10, 12, false, MotionSource::Display);
    auto final = MotionPlan::capture(p, tracks, 10, 12, false);
    require(display.result.sources.size() == 1 && display.result.sources.front().id == id &&
                final.result.sources.empty(),
            "draft must appear only in playback");
    p.lock_track(ib, 1, true);
    p.lock_sheet(true);
    refused([&] { p.mark_blank(ib, 0, 2); }, "locked sheet was modified");
    refused([&] { p.sheet()->set_direction(ascii("cue"), 1); }, "locked sheet direction edited");
    p.finish_cut(p.publish_cut(dest, ib, true).get());
    auto disk = Project::open(dest);
    require(disk.sheet_locked() && disk.timeline_tracks() == 3 && disk.displayed(ib, r, 11) &&
                disk.drawing(*disk.displayed(ib, r, 10)).number == "3",
            "draft or lock lost");
    disk.lock_sheet(false);
    refused([&] { mark(disk, 1, 0, "7"); }, "locked track edited on Xsheet");
    refused([&] { disk.plan_move(ib, {}, {r, 10}, {1, 12}, false); }, "locked drop");
    disk.lock_track(ib, 1, false);
    auto back = disk.plan_move(ib, {}, {r, 10}, {1, 12}, false);
    require(disk.move_films(back) && !disk.displayed(ib, r, 10) && disk.resolve(ib, 1, 12), "draft promotion");
    disk.finish_cut(disk.publish_cut(dest, ib, true).get());
    auto round = Project::open(dest);
    require(!round.displayed(ib, r, 11) && round.resolve(ib, 1, 13) && !round.resolve(ib, 1, 14) &&
                round.drawing(*round.resolve(ib, 1, 12)).track == "B",
            "draft promotion after reopen");
}
void assignments(const fs::path& dest) {
    auto p = test_cut();
    const auto b = *p.resolve(ib, 1, 0);
    const auto a = *p.resolve(ib, 0, 0);
    const auto before = p.sheet()->data().derived_layers;
    refused([&] { p.place_exposure(ib, 0, 15, b); }, "mapped over an existing drawing number");
    require(p.place_exposure(ib, 0, 15, b, "A7") && p.resolve(ib, 0, 16) == b && !p.resolve(ib, 0, 14) &&
                p.resolve(ib, 0, 0) == a,
            "cross-folder assignment shifted other cells");
    require(p.replay_timing(false) && p.sheet()->data().derived_layers == before, "assignment undo");
    mark(p, 0, 13, "A7");
    require(!p.resolve(ib, 0, 13), "undo left a hidden number binding");
    require(p.place_exposure(ib, 0, 13, b, "A7") && p.resolve(ib, 0, 14) == b && p.replay_timing(false) &&
                !p.resolve(ib, 0, 14) && p.replay_timing(true) && p.resolve(ib, 0, 14) == b,
            "assignment to a missing number did not undo and redo as one command");
    const auto key = ScoreBank::Primary;
    require(p.place_exposure(key, 1, 4, a, "A1") && p.resolve(key, 1, 5) == a &&
                p.move_films(p.plan_resize(key, {1, 5}, TimelineEdge::Last, 6)) && !p.resolve(key, 1, 7) &&
                p.resolve(ib, 1, 4) != a,
            "editing the key bank affected inbetween timing");
    p.finish_cut(p.publish_cut(dest, ib, true).get());
    auto disk = Project::open(dest);
    require(disk.resolve(ib, 0, 15) && disk.resolve(ib, 0, 15) == disk.resolve(ib, 1, 0) &&
                disk.resolve(key, 1, 6) == disk.resolve(ib, 0, 0) && !disk.resolve(key, 1, 7),
            "custom assignments did not round-trip");
}
void cancel_holds() {
    auto p = test_cut();
    const auto prev = *p.resolve(ib, 0, 2), id = *p.resolve(ib, 0, 4);
    auto art = p.drawing(id).document;
    mark(p, 0, 6, "3");
    set_exposure(*p.sheet(), ib, 0, 5, {Mark::Inbetween, {}}, p.encoding());
    const auto original = p.sheet()->data().derived_layers;
    p.lock_track(ib, 0, true);
    refused([&] { p.cancel_exposure(ib, 0, 5); }, "canceled a locked exposure");
    p.lock_track(ib, 0, false);
    require(p.cancel_exposure(ib, 0, 5) && !p.resolve(ib, 0, 4) && !p.resolve(ib, 0, 5) &&
                p.resolve(ib, 0, 3) == prev && p.resolve(ib, 0, 6) == id && p.drawing(id).document == art &&
                (p.sheet()->data().derived_layers[0].cells[4].marker & 15) == 8 && !p.cancel_exposure(ib, 0, 4),
            "cancel merged neighboring exposures or kept the clicked hold");
    require(p.replay_timing(false) && p.sheet()->data().derived_layers == original && p.replay_timing(true) &&
                !p.resolve(ib, 0, 5),
            "cancel was not a single sheet edit");
    auto key = ScoreBank::Primary;
    require(p.place_exposure(key, 1, 15, id, "K3") && p.cancel_exposure(key, 1, 35) && !p.resolve(key, 1, 15) &&
                p.resolve(ib, 0, 6) == id,
            "primary cancellation at cut end");
    mark(p, 1, 9, "missing");
    require(p.cancel_exposure(ib, 1, 10) && !held_label(p.sheet()->data(), ib, 1, 9, p.encoding()),
            "could not cancel an exposure with no matching film");
    auto draft = p.add_draft("test");
    p.set_draft(draft, 0, id);
    p.set_draft(draft, 5, prev);
    p.lock_sheet(true);
    refused([&] { p.cancel_exposure(ib, draft, 3); }, "locked sheet let a draft be cancelled");
    p.lock_sheet(false);
    require(p.cancel_exposure(ib, draft, 3) && !p.displayed(ib, draft, 0) && !p.displayed(ib, draft, 4) &&
                p.displayed(ib, draft, 5) == prev && p.replay_timing(false) && p.displayed(ib, draft, 3) == id,
            "draft cancellation lost adjacent holds or draft history");
}
void resize_holds(const fs::path& dest) {
    auto p = test_cut();
    const auto three = *p.resolve(ib, 0, 4), four = *p.resolve(ib, 0, 6);
    const auto before = p.sheet()->data().derived_layers;
    auto head = TimelineEdge::First, tail = TimelineEdge::Last;
    require(!p.timeline_span(ib, {0, 11}) && p.timeline_span(ib, {0, 5})->source.second == 4 &&
                p.plan_resize(ib, {0, 5}, head, 4).spans.empty(),
            "wrong hold under pointer");
    auto trim = p.plan_resize(ib, {0, 5}, head, 22);
    require(!trim.overwrite && p.move_films(trim) && !p.resolve(ib, 0, 4) && p.resolve(ib, 0, 5) == three &&
                p.resolve(ib, 0, 6) == four && p.timeline_span(ib, {0, 5})->count == 1,
            "left handle crossed its anchor");
    require(p.replay_timing(false) && p.sheet()->data().derived_layers == before && p.replay_timing(true),
            "head trim undo or redo");
    auto grow = p.plan_resize(ib, {0, 5}, head, 3);
    require(grow.overwrite && !p.move_films(grow) && p.resolve(ib, 0, 3) != three && p.move_films(grow, true) &&
                p.resolve(ib, 0, 2) != three && p.resolve(ib, 0, 3) == three && p.resolve(ib, 0, 5) == three &&
                p.resolve(ib, 0, 6) == four,
            "extend left did not preserve the previous hold prefix");
    auto overlap = p.plan_resize(ib, {0, 5}, tail, 6);
    require(overlap.overwrite && !p.move_films(overlap) && p.move_films(overlap, true) &&
                p.resolve(ib, 0, 6) == three && p.resolve(ib, 0, 7) == four && p.resolve(ib, 0, 8) != four,
            "right handle did not preserve the next hold suffix");
    require(p.move_films(p.plan_resize(ib, {0, 6}, tail, 0)) && p.resolve(ib, 0, 3) == three && !p.resolve(ib, 0, 4) &&
                !p.resolve(ib, 0, 6) && p.resolve(ib, 0, 7) == four,
            "tail trim leaked a hold");
    auto stale = p.plan_resize(ib, {0, 3}, tail, 5);
    p.lock_track(ib, 0, true);
    refused([&] { p.plan_resize(ib, {0, 3}, tail, 4); }, "edited locked track");
    p.lock_track(ib, 0, false);
    refused([&] { p.move_films(stale); }, "accepted outdated trim");
    p.lock_sheet(true);
    refused([&] { p.plan_resize(ib, {0, 3}, head, 1); }, "edited locked sheet");
    p.lock_sheet(false);
    require(p.move_films(p.plan_resize(ib, {0, 8}, tail, 35)) && p.resolve(ib, 0, 35) == p.resolve(ib, 0, 8),
            "expand through blank to end of cut");
    const auto row = p.add_draft("D");
    p.set_draft(row, 1, three);
    p.set_draft(row, 4, four);
    p.set_draft(row, 9, 0);
    require(p.move_films(p.plan_resize(ib, {row, 3}, tail, 5), true) && p.displayed(ib, row, 5) == three &&
                p.displayed(ib, row, 6) == four && !p.displayed(ib, row, 9),
            "draft lost next hold");
    require(p.move_films(p.plan_resize(ib, {row, 2}, head, 3)) && !p.displayed(ib, row, 2) &&
                p.displayed(ib, row, 3) == three && p.replay_timing(false) && p.displayed(ib, row, 1) == three &&
                p.replay_timing(true),
            "draft trim history");
    p.finish_cut(p.publish_cut(dest, ib, true).get());
    auto disk = Project::open(dest);
    require(disk.resolve(ib, 0, 3) && !disk.resolve(ib, 0, 4) && disk.resolve(ib, 0, 7) &&
                disk.resolve(ib, 0, 35) == disk.resolve(ib, 0, 8) && !disk.displayed(ib, row, 2) &&
                disk.displayed(ib, row, 5) == disk.resolve(ib, 0, 3) &&
                disk.displayed(ib, row, 6) == disk.resolve(ib, 0, 7),
            "resized holds did not survive reopening");
}
void copy_and_replace() {
    auto p = test_cut();
    auto id = *p.resolve(ib, 0, 4), one = *p.resolve(ib, 1, 0);
    mark(p, 1, 2, "1");
    const auto prior = p.sheet()->data().derived_layers;
    auto action = p.plan_move(ib, {}, {0, 4}, {1, 1}, true);
    require(action.overwrite && !p.move_films(action) && prior == p.sheet()->data().derived_layers,
            "unconfirmed overwrite");
    require(p.move_films(action, true) && p.resolve(ib, 0, 4) == id && p.resolve(ib, 1, 0) == one &&
                p.resolve(ib, 1, 3) == one && p.resolve(ib, 1, 1) == p.resolve(ib, 1, 2) && p.resolve(ib, 1, 1) != id,
            "copy or restore destination tail");
    refused([&] { p.plan_move(ib, {}, {0, 4}, {0, 35}, true); }, "drop exceeded end");
}
void live_mask_move(const fs::path& dest) {
    auto p = test_cut();
    const auto consumer = *p.resolve(ib, 0, 0), source = *p.resolve(ib, 0, 4);
    auto& doc = *p.drawing(consumer).document;
    auto at = std::size_t(doc.data.current_layer);
    auto choices = mask_choices(p, consumer, at);
    auto found = std::ranges::find(choices, source, &MaskChoice::drawing);
    require(found != choices.end(), "missing source drawing");
    MaskEdit edit{p.key(consumer), doc.data.layers[at].common.runtime_identity, *found};
    publish_masks(p, prepare_masks(p, edit).get());
    require(doc.data.layers[at].appearance.mask_source.has_value(), "missing live mask");
    doc.transact("Filter",
                 [&](auto& data) { data.layers[at].appearance.effects.nodes.push_back(fx::make(fx::Op::Invert)); });
    edit.target = p.key(consumer);
    edit.effect = {0, 1};
    publish_masks(p, prepare_masks(p, edit).get());
    p.finish_cut(p.publish_cut(dest, ib, true).get());
    // Make sure returning to the mask via drawing history also resolves
    // the new name and does not create an extra artwork undo step.
    doc.transact("Toggle draft", [&](auto& d) { d.layers[at].appearance.draft = true; });
    require(p.move_films(p.plan_move(ib, {}, {0, 4}, {1, 8}, false)), "move matte");
    auto follows = [&](const Project& project, std::size_t row, std::size_t frame) {
        auto drawing = *project.resolve(ib, 0, 0);
        const auto& style = project.drawing(drawing).document->data.layers.at(at).appearance;
        const auto& src = project.drawing(*project.resolve(ib, row, frame));
        require(style.effects.nodes.size() == 1 && style.effects.nodes[0].mask_source == style.mask_source &&
                    style.mask_source && style.mask_source->track == src.track &&
                    style.mask_source->drawing == src.name && !prepare_masks(project, {}).get().missing,
                "mask lost the source on track change");
    };
    follows(p, 1, 8);
    doc.undo();
    require(!doc.data.layers[at].appearance.draft, "move consumed drawing undo");
    follows(p, 1, 8);
    p.finish_cut(p.publish_cut(p.source_path(), ib, true).get());
    follows(Project::open(dest), 1, 8);
    require(p.replay_timing(false), "undo matte move");
    follows(p, 0, 4);
    require(p.replay_timing(true), "redo matte move");
    follows(p, 1, 8);
}
void hold_overrides() {
    auto p = test_cut();
    const auto owner = *p.resolve(ib, 0, 0), alt = *p.resolve(ib, 1, 0);
    auto key = p.bind_film(owner, alt, FilmStage::Chief);
    require(p.display_as(0, 1, FilmStage::Chief, alt, key), "preview setup");
    require(p.move_films(p.plan_resize(ib, {0, 1}, TimelineEdge::First, 1)) && !p.displayed(ib, 0, 0) &&
                p.displayed(ib, 0, 1) == alt && p.replay_timing(false) && p.displayed(ib, 0, 0) == alt,
            "display did not follow the resized key");
    require(p.move_films(p.plan_move(ib, {}, {0, 4}, {1, 8}, false)), "move adjacent film");
    require(p.displayed(ib, 0, 1) == alt, "an unrelated move cleared the chosen film");
    require(p.move_films(p.plan_move(ib, {}, {0, 0}, {1, 18}, false)) && p.displayed(ib, 1, 19) == alt &&
                p.resolve(ib, 1, 19) == owner,
            "display failed to follow a whole film");
    require(p.replay_timing(false) && p.displayed(ib, 0, 1) == alt, "display did not move back on undo");
    require(p.unbind_film(key), "remove binding");
    require(p.replay_timing(false) && p.displayed(ib, 0, 1) == owner, "timing undo resurrected an unlinked version");
}
void refill_number(const fs::path& dest) {
    auto p = test_cut();
    p.finish_cut(p.publish_cut(dest, ib, true).get());
    auto first = *p.resolve(ib, 0, 4), second = *p.resolve(ib, 1, 0);
    require(p.move_films(p.plan_move(ib, {}, {0, 4}, {1, 8}, false)) && p.drawing(first).number == "3",
            "move A3 to B3");
    require(p.move_films(p.plan_move(ib, {}, {1, 0}, {0, 10}, false)) && p.drawing(second).number == "3",
            "reuse the vacant A3");
    if (!p.packed()) {
        // Even though the slot will be reused, the outgoing A3 bytes still
        // have to match. Do not replace someone else's intervening edit.
        auto file = p.drawing(first).document->path;
        auto previous = read_file(file), sheet = read_file(p.sheet_path());
        auto changed = previous;
        changed.back() ^= 1;
        write_file_atomic(file, changed);
        refused([&] { (void)p.publish_cut(p.source_path(), ib, true).get(); },
                "overwrote a changed source at reused slot");
        require(read_file(file) == changed && read_file(p.sheet_path()) == sheet &&
                    !fs::exists(file.parent_path().parent_path() / "B" / "B3.dga"),
                "conflict published part of move");
        write_file_atomic(file, previous);
    }
    auto save = [&] { p.finish_cut(p.publish_cut(p.source_path(), ib, true).get()); };
    save();
    auto read = Project::open(dest);
    auto lines = [&](std::size_t row, std::size_t f) {
        return vector_line_plane_references(*read.drawing(*read.resolve(ib, row, f)).document->data.active_plane());
    };
    require(!read.resolve(ib, 0, 4) && !read.resolve(ib, 1, 0) && lines(1, 8).size() == 1 && lines(0, 10).empty(),
            "refilling a vacated name saved the wrong film");
    require(p.replay_timing(false) && p.replay_timing(false), "undo two moves");
    save();
    read = Project::open(dest);
    require(lines(0, 4).size() == 1 && lines(1, 0).empty() && !read.resolve(ib, 1, 8),
            "undo reassigned artwork by filename");
    require(p.replay_timing(true) && p.replay_timing(true), "redo two moves");
    save();
    read = Project::open(dest);
    require(lines(1, 8).size() == 1 && lines(0, 10).empty(), "redo changed the artwork");
}

void conflict(const fs::path& dir) {
    auto p = test_cut();
    p.finish_cut(p.publish_cut(dir, ib, true).get());
    auto id = *p.resolve(ib, 0, 4);
    auto source = p.drawing(id).document->path;
    auto prior = read_file(p.sheet_path());
    require(p.move_films(p.plan_move(ib, {}, {0, 4}, {1, 8}, false)), "move for conflict");
    auto target = dir / "Inbetween" / "B" / "B3.dga";
    write_file_atomic(target, ascii("unrelated"));
    refused([&] { (void)p.publish_cut(dir, ib, true).get(); }, "replaced another drawing");
    require(fs::exists(source) && read_file(target) == ascii("unrelated") && read_file(p.sheet_path()) == prior,
            "partial rename on conflict");
    fs::remove(target);
    write_file_atomic(source, ascii("external edit"));
    refused([&] { (void)p.publish_cut(dir, ib, true).get(); }, "stale source accepted");
    require(read_file(source) == ascii("external edit") && !fs::exists(target) && read_file(p.sheet_path()) == prior,
            "failure modified source");
}
}  // namespace
int main() try {
    Temporary tmp;
    copy_and_replace();
    cancel_holds();
    assignments(tmp.path / "assigned.star");
    for (const auto& file : {"folder", "cut.star", "cut.zip"}) {
        std::cout << file << std::endl;
        transfer(tmp.path / file);
        quick_drafts(tmp.path / ("quick-" + std::string(file)));
        resize_holds(tmp.path / ("trim-" + std::string(file)));
    }
    std::cout << "draft" << std::endl;
    drafts(tmp.path / "draft.star");
    std::cout << "preserve display versions" << std::endl;
    hold_overrides();
    for (const auto& ext : {"", ".zip", ".star"}) {
        std::cout << "reused slots and linked masks " << ext << std::endl;
        refill_number(tmp.path / ("reuse" + std::string(ext)));
        live_mask_move(tmp.path / ("mask" + std::string(ext)));
    }
    std::cout << "conflict" << std::endl;
    conflict(tmp.path / "conflict");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
