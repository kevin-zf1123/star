#include "recording.hpp"
#include "recording_store.hpp"
#include "movie_export.hpp"
#include "support.hpp"
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <algorithm>
#include <array>
#include <chrono>
#include <thread>
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
using namespace recording;
using Picture = spiderui::Picture;
Picture image(unsigned color, unsigned w = 320, unsigned h = 180) {
    auto img = std::make_shared<spiderui::Image>(w, h);
    for (std::size_t i = 0; i < img->rgba.size(); i += 4) {
        img->rgba[i] = std::uint8_t(color >> 16);
        img->rgba[i + 1] = std::uint8_t(color >> 8);
        img->rgba[i + 2] = std::uint8_t(color);
        img->rgba[i + 3] = 255;
    }
    return img;
}
constexpr unsigned red = 0xe31b20, green = 0x31dd19, blue = 0x163fe1, black = 0x181818;
void video(const fs::path& path, std::vector<unsigned> colors, int width = 320, int height = 180, bool pad = false) {
    require(fs::is_regular_file(path) && fs::file_size(path) > 64, "missing movie");
#ifdef __APPLE__
    auto reader = media::open(path);
    auto info = reader->info();
    require(static_cast<int>(info.width) == width && static_cast<int>(info.height) == height &&
                std::llround(info.seconds * 60) == static_cast<std::int64_t>(colors.size()),
            "recording size or rate");
    for (std::size_t i = 0; i < colors.size(); ++i) {
        auto frame = reader->video((i + .2) / 60.);
        require(frame && frame->width == unsigned(width) && frame->height == unsigned(height), "frame not decodable");
        auto verify = [&](unsigned x, unsigned y, unsigned expected) {
            const auto offset = std::size_t(y * width + x) * 4;
            for (int channel = 0; channel < 3; channel++) {
                auto actual = static_cast<int>(frame->rgba.at(offset + channel));
                const auto goal = static_cast<int>((expected >> (16 - 8 * channel)) & 255);
                if (std::abs(actual - goal) > 25)
                    throw std::runtime_error("recording color at frame " + std::to_string(i) + " actual " +
                                             std::to_string(actual) + " expected " + std::to_string(goal));
            }
        };
        verify(width / 2, height / 2, colors[i]);
        if (pad && i == 1) {
            verify(4, 4, 0xffffff);
            verify(75, 50, colors[i]);
        }
    }
#endif
}
std::vector<fs::path> movies(const fs::path& root) {
    std::vector<fs::path> found;
    if (fs::is_directory(root))
        for (auto& entry : fs::recursive_directory_iterator(root))
            if (entry.path().extension() == ".mp4" || entry.path().extension() == ".mov")
                found.push_back(entry.path());
    std::ranges::sort(found);
    return found;
}
void output(media::RecordingExport export_job, const fs::path& file, std::size_t count) {
    std::atomic_size_t done{}, total{};
    export_job(file, {}, done, total);
    require(done == count && total == count, "movie progress lost completed steps");
}
void packets() {
    for (bool native : {false, true}) {
        auto enc = media::recording_encoder(320, 180, native);
        std::unique_ptr<media::RecordingDecoder> decoder;
        for (int i = 0; i < 6; i++) {
            auto im = std::make_shared<spiderui::Image>(*image(red));
            for (unsigned x = 0; x < 320; x++) {
                auto pos = 4 * (320 * (42 + i) + x);
                im->rgba[pos] = std::uint8_t(x);
                im->rgba[pos + 1] = std::uint8_t(x * 37u);
            }
            const bool boundary = i == 0 || i == 3;
            auto frame = enc->encode(im, boundary);
            if (!decoder)
                decoder = media::recording_decoder(frame.hevc());
            require(!boundary || frame.key, "forced key lost");
            auto decoded = decoder->decode(frame);
            require(decoded && decoded->width == 320 && decoded->height == 180, "recording geometry");
            if (!frame.hevc())
                require(decoded->rgba == im->rgba, "portable predictive run encoding changed pixels");
        }
    }
}
void ledger(const fs::path& root) {
    auto db = root / "cache/recordings.sqlite3";
    const auto name = "file:" + utf8(root / "A.star");
    auto folder = root / path_of("作画记录") / "A.star";
    const auto art = image(red);
    {
        Store storage(db);
        auto cut = storage.find(name, true);
        storage.configure(cut, {true, false});
        auto add = [&](std::string owner, std::uint64_t revision, unsigned color, bool key = false) {
            storage.append(cut, {owner, {owner == "A" ? 1u : 2u, revision}, revision, key}, image(color));
        };
        add("A", 1, red);
        add("A", 2, black);
        add("B", 1, green);
        add("B", 2, blue);
        add("A", 3, blue);
        add("A", 4, red, true);
        auto before = storage.entries(cut);
        require(before.size() == 6 && !before[0].parent && !before[2].parent && !before[4].parent && !before[5].parent,
                "switch or display change lost sync frame");
        auto live = movies(folder);
        require(live.size() == 1, "one resolution split into multiple files");
        video(live.front(), {red, black, green, blue, blue, red});
        auto frozen = storage.snapshot(cut);
        require(storage.undo(cut, "A", 1, false) == 3, "removed steps of another drawing");
        auto after = storage.entries(cut);
        require(after.size() == 3 && after[0].id == before[0].id && after[1].id == before[2].id &&
                    after[2].id == before[3].id && (!after[2].parent || after[2].parent == after[1].id),
                "surviving predictions were not compacted");
        output(std::move(frozen), root / "frozen.mp4", 6);
        frozen = {};
        video(root / "frozen.mp4", {red, black, green, blue, blue, red});
        live = movies(folder);
        require(live.size() == 1, "retired video kept after reader released its snapshot");
        video(live.front(), {red, green, blue});
        add("A", 5, black);
        auto other = storage.find("new:separate", true);
        storage.append(other, {"A", {9, 4}, 4}, art);
        storage.clear(other);
        require(storage.status(cut).count == 4 && !storage.status(other).count, "recording leaked between projects");
    }
    {
        Store storage(db);
        auto cut = storage.find(name);
        require(storage.status(cut).options == recording::Options{true, false} && storage.status(cut).count == 4,
                "resume lost local options or frame count");
        storage.append(cut, {"fresh", {1, 1}, 1}, image(blue));
        auto entries = storage.entries(cut);
        require(!entries.back().parent, "reopened encoder depended on an earlier session");
        output(storage.snapshot(cut), root / "cut.mp4", 5);
        video(root / "cut.mp4", {red, green, blue, black, blue});
        auto before_trim = storage.snapshot(cut);
        require(storage.undo(cut, "fresh", 0, false) == 1, "recording tail was not removed");
        storage.append(cut, {"new", {3, 17}, 1}, image(green));
        output(std::move(before_trim), root / "before-trim.mp4", 5);
        before_trim = {};
        video(root / "before-trim.mp4", {red, green, blue, black, blue});
        output(storage.snapshot(cut), root / "after-trim.mp4", 5);
        video(root / "after-trim.mp4", {red, green, blue, black, green});
        storage.clear(cut);
        require(movies(folder).empty() && !storage.status(cut).count, "clear did not remove all project segments");
        refused([&] { storage.snapshot(cut); }, "empty export");
        // A retained branch can depend on a deleted middle step. Test both
        // exact-cache promotion and reconstruction after cache eviction.
        for (bool resident : {false, true}) {
            auto retained = image(blue);
            storage.append(cut, {"A", {1, 10}, 1}, art);
            storage.append(cut, {"A", {1, 11}, 2}, image(black));
            storage.append(cut, {"A", {1, 12}, 3}, retained);
            storage.undo(cut, "A", 2, true);
            if (!resident)
                retained.reset();
            require(storage.undo(cut, "A", 1, false) == 1, "previously retained branch erased");
            auto keep = storage.entries(cut);
            require(keep.size() == 2 && !keep[1].parent, "surviving prediction did not become a key");
            video(movies(folder).at(0), {red, blue});
            storage.clear(cut);
        }
        storage.append(cut, {"M", {3, 1}, 1}, image(red, 320, 180));
        storage.append(cut, {"M", {3, 2}, 2}, image(green, 200, 100));
        storage.append(cut, {"M", {3, 3}, 3}, image(blue, 320, 180));
        require(movies(folder).size() == 3, "canvas resize did not start a new video");
        output(storage.snapshot(cut), root / "mixed.mp4", 3);
        video(root / "mixed.mp4", {red, green, blue}, 320, 180, true);
        storage.undo(cut, "M", 1, false);
        require(movies(folder).size() == 1 && storage.status(cut).count == 1, "rewind over a size boundary");
        storage.clear(cut);
        const auto untitled = storage.find("new:123", true);
        storage.append(untitled, {"D", {5, 1}, 1}, art);
        const auto saved = storage.relocate(untitled, "file:" + utf8(root / "saved.clip"), true);
        require(saved == untitled && movies(root / path_of("作画记录") / "saved.clip").size() == 1,
                "first save detached the movie");
        storage.clear(saved);
        fs::create_directories(root / "readonly");
        write_file_atomic(root / "readonly" / path_of("作画记录"), {art->rgba.data(), 32});
        auto limited = storage.find("file:" + utf8(root / "readonly" / "art.zip"), true);
        storage.append(limited, {"art", {1, 1}, 1}, art);
        require(storage.status(limited).count == 1 && movies(root / "cache" / "Local").size() == 1,
                "blocked recording directory did not use local storage");
        storage.clear(limited);
    }
}
void events(const fs::path& root) {
    auto p = Project::create(320, 180, 144, 2, false);
    auto worker = recording::writer(root / "events");
    recording::Session record(worker, p, "test");
    auto wait = [&] {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (record.busy()) {
            require(std::chrono::steady_clock::now() < deadline, "writer timed out");
            std::this_thread::yield();
        }
        if (auto e = record.error(); !e.empty())
            throw std::runtime_error(e);
    };
    wait();
    require(record.ready() && !record.enabled() && !record.count(), "recording not opt-in");
    record.enable(p, true);
    record.keep(false);
    auto a = p.drawings()[0].id, b = p.drawings()[1].id;
    auto step = [&](DrawingId id) {
        auto& d = p.drawing(id);
        d.document->transact("stroke", [](DocumentData& data) {
            data.active_plane()->raster->set_pixel(4, 6, Pixel::rgba8(0, 22, 54));
        });
        record.observe(d, true);
        return p.key(id);
    };
    auto stale = step(a);
    auto first = step(a);
    record.complete(stale, image(black));
    auto next = step(b);
    record.complete(next, image(green));
    require(record.count() == 0 && record.waiting() == 2, "out-of-order cache result was appended early");
    record.complete(first, image(red));
    wait();
    require(record.count() == 2, "stale render substituted for a missing result");
    auto& paper = *p.drawing(b).document;
    paper.set_visibility(0, {}, false);
    const auto hidden = p.key(b);
    record.observe(p.drawing(b), true);
    record.complete(hidden, image(red));
    wait();
    require(record.count() == 3, "layer visibility not recorded");
    paper.set_visibility(0, {}, true);
    record.observe(p.drawing(b), true, hidden.generation);
    wait();
    require(record.count() == 2 && !record.waiting(), "undo visibility erased an adjacent drawing step");
    auto lost = step(a);
    record.complete(lost, {});
    auto other = step(b);
    p.drawing(a).document->undo();
    record.observe(p.drawing(a), true);
    require(record.pending(other), "unrelated undo discarded another pending cel");
    record.complete(other, image(blue));
    wait();
    require(record.count() == 3, "missing image changed another cel");
    p.drawing(a).document->undo();
    record.observe(p.drawing(a), true);
    output(record.snapshot().get(), root / "events.mp4", 2);
    video(root / "events.mp4", {green, blue});
    p.drawing(a).document->redo();
    record.observe(p.drawing(a), true);
    record.complete(p.key(a), image(red));
    record.keep(true);
    p.drawing(a).document->undo();
    record.observe(p.drawing(a), true);
    record.complete(p.key(a), image(black));
    wait();
    require(record.count() == 4, "retained undo or redo lost");
    record.enable(p, false);
    step(a);
    wait();
    require(record.count() == 4 && !record.waiting(), "pause cleared the recording or accepted an event");
    record.clear();
    wait();
    require(!record.count(), "clear left frames");
}
}  // namespace
int main() try {
    Temporary tmp;
    packets();
    ledger(tmp.path);
    events(tmp.path);
    std::cout << "Recording segments, cache ordering, I/P dependencies, resume, export and selective undo passed\n";
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
