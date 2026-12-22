#include "retas/studio/motion.hpp"
#include "retas/studio/session.hpp"
#include "retas/vector_color_metadata.hpp"
#include "support.hpp"
#include <algorithm>
#include <iostream>
using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto ib = ScoreBank::Derived, key = ScoreBank::Primary;
constexpr auto chief = FilmStage::Chief, direction = FilmStage::Direction;
Project cut() {
    CutSpec spec;
    spec.width = 120;
    spec.height = 96;
    spec.frames = 20;
    spec.tracks = 2;
    spec.hold = 2;
    spec.drawings = 7;
    auto p = Project::create_cut(spec);
    set_exposure(*p.sheet(), ib, 0, 14, {Mark::Drawing, "4"}, p.encoding());
    set_exposure(*p.sheet(), ib, 0, 15, {Mark::Blank, {}}, p.encoding());
    p.add_drawing(key, 0, 2, "8", true);
    p.add_drawing(key, 0, 4, "12", true);
    p.seek(ib, 0, 7);
    return p;
}
std::shared_ptr<const Bytes> frozen() {
    auto doc = make_document(120, 96, 32);
    auto plane = doc.active_plane();
    plane->raster->set_pixel(50, 37, Pixel::rgba8(6, 198, 170, 255));
    plane->pixels_changed = true;
    return std::make_shared<const Bytes>(encode_cel(doc));
}
void preview() {
    auto p = cut();
    const auto before = p.sheet()->data().derived_layers;
    const auto film = *p.resolve(ib, 0, 7), original = *p.resolve(key, 0, 7);
    const auto eye = p.bind_image(film, chief, "A4_ZZ.png", frozen());
    const auto shown = p.film_version(eye)->image;
    auto revision = p.display_revision();
    require(p.display_as(0, 7, chief, shown, eye) && p.display_revision() != revision, "choose a revision on a hold");
    auto* segment = p.display_at(ib, 0, 6);
    require(segment && segment->first == 6 && segment->last == 7 && segment->owner == film && segment->image == shown,
            "wrong contiguous exposure");
    require(p.displayed(ib, 0, 7) == shown && p.displayed(ib, 0, 14) == film && !p.display_at(ib, 1, 7) &&
                p.displayed(key, 0, 7) == original && p.resolve(ib, 0, 7) == film,
            "substitution leaked out of its exposure");
    p.seek_display(ib, 0, 6);
    require(p.active_id() == shown && !p.editable(), "read-only version active");
    const MotionTrack tracks[]{{ib, 0}};
    auto preview = MotionPlan::capture(p, tracks, 0, 16, false, MotionSource::Display);
    auto authored = MotionPlan::capture(p, tracks, 0, 16, false);
    auto first = [](const MotionPlan& plan, unsigned f) {
        return plan.result.unique.at(plan.result.frames.at(f)).drawings.at(0);
    };
    require(first(preview, 6) == shown && first(preview, 7) == shown && first(preview, 14) == film &&
                first(authored, 7) == film && p.sheet()->data().derived_layers == before,
            "preview versus final artwork");
    require(p.display_as(0, 6, FilmStage::Key, original), "replace by original");
    p.seek_display(ib, 0, 7);
    require(p.active_id() == original && p.editable(), "original is editable");
    set_exposure(*p.sheet(), ib, 0, 7, {Mark::Blank, {}}, p.encoding());
    require(!p.displayed(ib, 0, 7) && p.displayed(ib, 0, 6) == original, "split hold retained stale target");
    require(p.clear_displays() && p.displayed(ib, 0, 6) == film, "clear all");
    set_exposure(*p.sheet(), ib, 0, 7, {Mark::Drawing, "4"}, p.encoding());
    require(p.display_as(0, 7, chief, shown, eye) && p.display_at(ib, 0, 6)->last == 7,
            "adjacent identical labels split");
    require(p.unbind_film(eye) && !p.display_at(ib, 0, 6), "removed version still active");
    require(!p.display_as(0, 6, chief, shown, eye), "stale menu accepted removed binding");
}
void correction_sheets(const fs::path& dest) {
    auto p = cut();
    const auto film = *p.resolve(ib, 0, 7), original = *p.resolve(key, 0, 7);
    const auto score = encode_score(p.sheet()->data());
    const auto a = p.new_correction(film, FilmStage::Supervisor);
    const auto b = p.new_correction(original, chief);
    const auto c = p.new_correction(film, FilmStage::Supervisor);
    const auto first = p.film_version(a)->image, second = p.film_version(b)->image;
    require(p.main_version(film, FilmStage::Supervisor)->id == a &&
                p.drawing(first).name != p.drawing(p.film_version(c)->image).name &&
                p.drawing(first).number != p.drawing(p.film_version(c)->image).number &&
                encode_score(p.sheet()->data()) == score,
            "adding another correction displaced an existing revision or edited the exposure");
    p.activate(first);
    const auto& correction = p.active().document->data;
    require(p.editable() && correction.dga && correction.layers.front().family == 0x24400000 &&
                correction.base.width() == 120 && correction.base.height() == 96 &&
                p.reference_info(film, ReferenceScope::Drawing)->visible &&
                !p.reference_info(film, ReferenceScope::Drawing)->tracked,
            "new correction must be drawable over the target");
    const std::array<VectorBrushStrokeSample, 3> stroke{{{{3, 9}, .3}, {{11, 25}, .9}, {{40, 61}, .7}}};
    require(p.stroke(p.key(first), {}, 0xffff000000000000ull, stroke), "drawing on a new correction");
    p.reference(std::span(&second, 1));
    p.follow_original(true);
    auto local = *p.reference_info(film, ReferenceScope::Drawing);
    local.pose.x = 31;
    local.opacity = 47;
    require(p.configure_reference(local), "place local light");
    const auto generation = p.light_revision();
    require(p.clear_all_references() && !p.following() && !p.has_light_tables() && p.light_revision() > generation &&
                p.can_restore_references() && p.references().empty() && p.references_for(second).empty() &&
                p.film_versions().size() == 3,
            "clear all light tables");
    p.activate(second);
    require(p.restore_cleared_references() && p.following() && p.reference_info(original, ReferenceScope::Drawing) &&
                p.references(ReferenceScope::Shared).size() == 1,
            "restore inactive shared or local table");
    p.activate(first);
    require(p.reference_info(film, ReferenceScope::Drawing) == local, "undo clear lost placement");
    p.finish_cut(p.publish_cut(dest, ib, true).get());
    auto q = Project::open(dest);
    require(q.film_version(a) && q.film_version(b) && q.film_version(c) &&
                q.film_version(a)->owner == q.resolve(ib, 0, 6) && q.film_version(b)->owner == q.resolve(key, 0, 7),
            "correction owners changed on reopen");
    q.activate(q.film_version(a)->image);
    require(q.editable() && vector_line_plane_references(*q.active().document->data.active_plane()).size() == 1 &&
                q.reference_info(q.film_version(a)->owner, ReferenceScope::Drawing)->pose.x == 31,
            "saved correction lost ink or registration");
    require(q.clear_all_references(), "clear before save");
    if (q.packed())
        q.finish_cut(q.publish_cut(dest, ib, true).get());
    else
        q.save_mappings();
    auto final = Project::open(dest);
    require(!final.following() && !final.has_light_tables() && final.film_versions().size() == 3 &&
                !final.can_restore_references(),
            "reopened cut recreated cleared references or lost corrections");
    require(q.restore_cleared_references() && q.clear_all_references(), "second clear");
    const auto owner = q.film_version(a)->owner;
    q.reference(std::span(&owner, 1));
    require(!q.restore_cleared_references() && q.references().size() == 1, "stale restore overwrote new registrations");
}
void track_roles(const fs::path& dest) {
    auto p = cut();
    p.add_drawing(key, 1, 0, "4", true);
    p.add_drawing(key, 1, 7, "2", true);
    p.seek(ib, 0, 6);
    const FilmTrack under{ib, "A"}, original{key, "A"}, checks{key, "B"};
    const auto cover = *p.resolve(ib, 0, 6), drawing = *p.resolve(key, 0, 6);
    const auto before = *p.resolve(key, 1, 6), after = *p.resolve(key, 1, 7);
    const auto authored = encode_score(p.sheet()->data());
    const TrackRole by_frame{FilmStage::Supervisor, under, false}, by_number{FilmStage::Supervisor, under, true};
    require(p.assign_track(under, TrackRole{FilmStage::Cover}) &&
                p.assign_track(original, TrackRole{FilmStage::Key, under, false}) && p.assign_track(checks, by_frame) &&
                !p.assign_track(checks, by_frame) && p.track_stage(p.drawing(cover)) == FilmStage::Cover,
            "track roles should be independent of native track names");
    refused([&] { p.assign_track(under, by_frame); }, "track is its own target");
    auto linked = [](const Project& project, DrawingId id, std::size_t f, FilmStage stage, DrawingId image) {
        auto rows = project.related_films(id, f);
        return std::ranges::find(rows, std::pair{stage, image}) != rows.end();
    };
    require(linked(p, cover, 6, FilmStage::Supervisor, before) && linked(p, cover, 7, FilmStage::Supervisor, after) &&
                linked(p, after, 7, FilmStage::Cover, cover) && linked(p, after, 7, FilmStage::Key, drawing) &&
                p.related_films(cover, 15).empty() && p.original_at(0, 7).id == drawing,
            "a correction changed during a hold or extended across a blank");
    auto pairs = p.track_pairs(checks, by_frame);
    require(std::ranges::any_of(pairs,
                                [&](const auto& link) {
                                    return link.owner == cover && link.image == after && link.first == 7 &&
                                           link.last == 7;
                                }),
            "preview missed a correction beginning midway through a hold");
    require(p.assign_track(checks, by_number) && linked(p, cover, 7, FilmStage::Supervisor, before) &&
                linked(p, before, 7, FilmStage::Cover, cover) && p.track_pairs(checks, by_number).size() == 2 &&
                encode_score(p.sheet()->data()) == authored,
            "matching by number edited timing or followed the frame");
    p.finish_cut(p.publish_cut(dest, ib, true).get());
    auto q = Project::open(dest);
    const auto target = *q.resolve(ib, 0, 7);
    require(q.track_roles() == p.track_roles() && !q.light_modified() &&
                linked(q, target, 7, FilmStage::Supervisor, *q.resolve(key, 1, 0)),
            "track assignment did not reopen");
    require(q.assign_track(checks, {}) && q.related_films(target, 7).size() == 1 && !q.assign_track(checks, {}) &&
                q.track_stage(q.drawing(target)) == FilmStage::Cover,
            "clearing one role changed the rest of the group");
    if (q.packed())
        q.finish_cut(q.publish_cut(dest, ib, true).get());
    else
        q.save_mappings();
    auto r = Project::open(dest);
    require(r.track_roles().size() == 2 && !r.track_roles().contains(checks), "cleared track assignment came back");
}
void persistence(const fs::path& dir, const std::string& name) {
    auto p = cut();
    auto base = p.active_id();
    auto native = *p.resolve(key, 0, 7);
    auto a = p.bind_image(base, chief, "A4_ZZ.png", frozen());
    auto b = p.bind_image(base, chief, "A4_ZZ.png", frozen());
    auto c = p.bind_film(base, native, direction);
    require(p.main_version(base, chief)->id == a && p.main_version(base, direction)->id == c &&
                p.bind_film(base, native, direction) == c && p.film_versions().size() == 3,
            "per-role main");
    require(p.references().empty(), "binding silently registered a light table");
    auto va = *p.film_version(a), vb = *p.film_version(b);
    va.person = "artist-1";
    va.name = "Asa";
    va.complete = true;
    vb.person = "artist-2";
    vb.name = "Shu";
    vb.primary = true;
    require(p.edit_version(va) && p.edit_version(vb) && !p.film_version(a)->primary, "promote second revision");
    refused([&] { p.bind_film(base, base, chief); }, "self binding");
    auto out = dir / name;
    p.finish_cut(p.publish_cut(out, ib, true).get());
    auto q = Project::open(out);
    base = *q.resolve(ib, 0, 6);
    auto check = [&](const Project& reopened) {
        auto x = reopened.film_version(a), y = reopened.film_version(b), z = reopened.film_version(c);
        require(x && y && z && x->image != y->image && x->owner == reopened.resolve(ib, 0, 7) && y->owner == x->owner &&
                    x->complete && x->name == "Asa" && !x->primary && y->person == "artist-2" && !y->complete &&
                    y->primary && z->primary && z->image == reopened.resolve(key, 0, 7),
                "binding or assignment lost on reopen");
    };
    check(q);
    require(!q.light_modified() && q.references().empty(), "reopening dirtied metadata");
    auto local = dir / "session.msgpack";
    auto save = SessionArchive::save(q, {}, local, false).get();
    require(save.published && save.error.empty(), "session publication");
    auto restored = SessionArchive::read(local);
    check(restored.project);
    require(restored.project.drawings().size() == q.drawings().size(), "duplicated pinned sources after restore");
    auto after = *q.film_version(b);
    after.stage = direction;
    require(q.edit_version(after) && q.main_version(base, chief)->id == a && q.main_version(base, direction)->id == c &&
                !q.film_version(b)->primary,
            "stage reassignment");
    require(q.unbind_film(c) && q.main_version(base, direction)->id == b, "removed main was not replaced");
    if (q.packed())
        q.finish_cut(q.publish_cut(out, ib, true).get());
    else
        q.save_mappings();
    auto latest = Project::open(out);
    require(!latest.film_version(c) && latest.film_version(b)->primary && latest.film_version(a)->complete,
            "in-place metadata update");
    FilmSelection only{{ib, "A"}};
    auto file = dir / (name + "-subset.star");
    (void)latest.export_tracks(file, ib, only).get();
    auto reduced = Project::open(file);
    require(reduced.film_version(a) && reduced.film_version(b) && !reduced.resolve(key, 0, 7),
            "selected owner lost embedded revisions or included unselected film");
}
}  // namespace
int main() try {
    Temporary tmp;
    preview();
    for (auto name : {"folder", "cut.star", "cut.zip"}) {
        persistence(tmp.path, name);
        correction_sheets(tmp.path / ("correction-" + std::string(name)));
        track_roles(tmp.path / ("roles-" + std::string(name)));
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
