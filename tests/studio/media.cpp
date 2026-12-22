#include "retas/studio/session.hpp"
#include "support.hpp"
#include <nlohmann/json.hpp>
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
MediaClip video(const fs::path& path) {
    MediaClip c;
    c.file = path;
    c.info = {2., 160, 90, true};
    c.start = 3;
    c.trim = 12;
    c.opacity = .375;
    c.embedded = true;
    return c;
}
void clock_cases() {
    auto v = video("example.mp4");
    require(!v.at(2, 24) && v.at(3, 24) == .5 && v.at(38, 24) && !v.at(39, 24),
            "source trim and half-open movie range");
    require(v.at(23, 24) == v.at(23, 24, true), "movie audio clock");
    v.sound_start = -12;
    require(v.at(0, 24, true) == 1. && !v.at(0, 24), "detached negative audio position");
    v.start = 25;
    require(v.at(0, 24, true) == 1. && !v.at(24, 24), "dragging movie did not move detached audio");
    v.muted = true;
    require(!v.at(0, 24, true) && v.at(25, 24) && v.position(0, 24, true) == 1.,
            "mute removes audio but keeps the lane");
    v.sound_start.reset();
    v.visible = false;
    v.muted = false;
    require(!v.at(25, 24) && v.at(25, 24, true) == .5, "video and audio controls are independent");
}
void project_cases(const fs::path& tmp) {
    auto movie = tmp / fs::path(u8"参考 01.mov"), sound = tmp / "music.wav", path = tmp / "test.star";
    const Bytes data{7, 2, 88, 0, 47, 9};
    write_file_atomic(movie, data);
    write_file_atomic(sound, Bytes{30, 1, 2});
    CutSpec spec;
    spec.width = 64;
    spec.height = 40;
    auto p = Project::create_cut(spec);
    auto id = p.media().add(video(movie));
    MediaClip a;
    a.file = sound;
    a.info = {3, 0, 0, true};
    a.replaces_sheet_audio = true;
    a.start = 20;
    auto music = p.media().add(a);
    const auto recovery = tmp / "session.msgpack";
    auto receipt = SessionArchive::save(p, {}, recovery, false).get();
    require(receipt.recovered && receipt.published, "unsaved media recovery");
    auto restored = SessionArchive::read(recovery);
    require(restored.project.media().tracks() == p.media().tracks() && restored.project.modified(),
            "restore pending import");
    auto first = p.publish_cut(path, spec.bank, true);
    auto edit = *p.media().find(id);
    edit.start = 9;
    edit.sound_start = 12;
    edit.gain = .18;
    edit.view = MediaView::Subview;
    p.media().update(edit);
    p.finish_cut(first.get());
    require(p.modified() && p.media().find(id)->start == 9, "save race acknowledged newer edits");
    require(!fs::equivalent(p.media().find(id)->file, movie), "archive must own the video");
    fs::remove(movie);
    auto q = Project::open(path);
    require(q.media().tracks().size() == 2 && q.media().find(id)->start == 3 &&
                read_file(q.media().find(id)->file) == data,
            "reopen archived video");
    require(q.media().find(music)->replaces_sheet_audio, "score audio override lost");
    require(q.media().find(music)->file == sound && !q.media().find(music)->embedded, "external link was copied");
    int files = 0;
    for (auto& file : fs::directory_iterator(q.root() / "Media"))
        files += file.is_regular_file();
    require(files == 1, "soundtrack duplicate");
    fs::remove(sound);
    p.finish_cut(p.publish_cut(path, spec.bank, true).get());
    require(!p.modified(), "committed revision");
    auto reopen = Project::open(path);
    auto& v = *reopen.media().find(id);
    require(v.sound_start == 12 && v.start == 9 && v.opacity == .375 && v.gain == .18 && v.view == MediaView::Subview,
            "timing lost");
    require(!fs::exists(reopen.media().find(music)->file), "missing external reference must stay identifiable");
    auto copy = tmp / "export.star";
    (void)reopen.publish_cut(copy, spec.bank).get();
    auto out = Project::open(copy);
    require(read_file(out.media().find(id)->file) == data, "export dropped previously embedded video");
    auto oldpath = out.media().find(id)->file.lexically_relative(out.root());
    out.media().remove(id);
    out.finish_cut(out.publish_cut(copy, spec.bank, true).get());
    auto removed = Project::open(copy);
    require(!fs::exists(removed.root() / oldpath) && removed.media().tracks().size() == 1,
            "deleted movie retained by zip overlay");
    auto invalid = video(movie);
    invalid.trim = -1;
    refused([&] { p.media().add(invalid); }, "negative source time");
    auto bytes = p.media().recovery();
    auto j = nlohmann::json::from_msgpack(bytes);
    j["media"][0]["file"] = "../clip-1.mov";
    refused([&] { p.media().restore(nlohmann::json::to_msgpack(j)); }, "embedded path escaped media directory");
    auto before = read_file(path);
    p.media().add(video(movie));
    refused([&] { (void)p.publish_cut(path, spec.bank, true).get(); }, "missing import silently saved");
    require(read_file(path) == before && p.modified(), "failed media publication changed the archive");
}
}  // namespace
int main() {
    try {
        Temporary tmp;
        clock_cases();
        project_cases(fs::canonical(tmp.path));
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
