#include "frame_store.hpp"
#include "support.hpp"
#include <algorithm>
#include <iostream>
#include <thread>
#include <chrono>

using namespace retas;
using namespace retas::studio;
namespace {
using namespace std::chrono_literals;
void wait(auto&& condition) {
    auto begin = std::chrono::steady_clock::now();
    while (!condition()) {
        require(std::chrono::steady_clock::now() - begin < 10s, "async prefetch did not finish");
        std::this_thread::yield();
    }
}
auto picture(std::uint8_t value) {
    auto img = std::make_shared<spiderui::Image>(80, 80);
    img->color_space = 1;
    std::ranges::fill(img->rgba, value);
    return img;
}
void exercise(const fs::path& dir) {
    CachePolicy policy;
    policy.directory = dir;
    auto a = picture(12), b = picture(130), c = picture(198);
    policy.exposures = a->rgba.size() * 5 / 2;
    policy.film = 1;
    FrameStore cache(policy);
    auto key = [&](DrawingId id) {
        return cache.exposure(std::array<DrawingKey, 1>{{{id, 3}}}, 80, 80, {80, 80, true});
    };
    auto ka = key(1), kb = key(2), kc = key(3);
    const std::array<DrawingKey, 1> cel{{{1, 3}}};
    auto camera = [&](StageSample pose) { return cache.exposure(cel, 80, 80, {80, 80, true}, {}, std::array{pose}); };
    StageSample move;
    move.inverse[2] = .125;
    auto turned = move;
    turned.inverse[1] = .007;
    auto masked = move;
    masked.inset[0] = 2;
    auto faded = move;
    faded.opacity = .85;
    require(camera(move) == camera(move) && camera(move) != camera({}) && camera(move) != camera(turned) &&
                camera(move) != camera(masked) && camera(move) != camera(faded) && camera(move) != ka,
            "exposure cache confused distinct camera positions, gates, opacity or native drawings");
    cache.publish(ka, a);
    cache.publish(kb, b);
    require(cache.picture(ka) == a, "memory hit did not retain image identity");
    cache.publish(kc, c);
    require(cache.contains(ka) && !cache.contains(kb) && cache.contains(kc) && cache.stats().writes == 1 &&
                cache.stats().exposures <= policy.exposures,
            "least recently used exposure");
    cache.prefetch(std::array{kb, ka});
    wait([&] { return cache.contains(kb); });
    require(cache.picture(kb)->rgba == b->rgba, "prefetched wrong exposure");
    require(cache.stats().disk_hits >= 1 && cache.contains(ka), "prefetch evicted its own lookahead");
    const std::array<DrawingKey, 2> first{{{1, 3}, {2, 3}}}, second{{{2, 3}, {1, 3}}};
    require(cache.exposure(first, 80, 80, {80, 80, true}) != cache.exposure(second, 80, 80, {80, 80, true}),
            "different track order aliased");
    require(ka != cache.exposure(std::array<DrawingKey, 1>{{{1, 4}}}, 80, 80, {80, 80, true}) &&
                ka != cache.exposure(std::array<DrawingKey, 1>{{{1, 3}}}, 80, 80, {32, 32, true}),
            "wrong generation or resolution");
    Result ink;
    ink.key = {{23, 4}, {0, 0, 80, 80}};
    ink.background = PreviewPixel{230, 40, 70, 255};
    ink.pixels.resize(80 * 80);
    ink.pixels[70] = {0, 63, 128, 189};
    ink.pixels.back() = {0, 0, 0, 0};
    cache.retain(ink);
    require(!cache.contains(cache.token(ink.key)) && cache.stats().films <= policy.film, "film cap");
    Result again;
    again.key = ink.key;
    require(cache.read(again) && again.background == ink.background && again.pixels == ink.pixels,
            "disk cel lost alpha or invisible color");
    again.key.motion_check = true;
    require(!cache.read(again), "motion layers and editing layers aliased");
    auto shadow = again.key;
    shadow.motion_show_shadow = true;
    require(cache.token(shadow) != cache.token(again.key), "back-paint reused a line-only source");
    auto solid = ThumbnailRequest{80, 80, true};
    auto painted = solid;
    painted.show_shadow = true;
    const std::array one{DrawingKey{1, 3}};
    require(cache.exposure(one, 80, 80, painted) != cache.exposure(one, 80, 80, solid),
            "back-paint reused a line-only composite");
    solid.transparent = true;
    require(cache.exposure(one, 80, 80, painted) != cache.exposure(one, 80, 80, solid),
            "back-paint aliased a transparent video exposure");
    Result next;
    next.key = ink.key;
    next.key.drawing.generation++;
    require(!cache.read(next), "stale version was displayed");
}
void lifecycle(const fs::path& root) {
    CachePolicy policy;
    policy.directory = root / "session-cache";
    FrameStore frames(policy);
    auto a = Project::create(80, 80, 144, 2);
    auto b = Project::create(80, 80, 144, 1);
    frames.register_project(a);
    frames.register_project(b);
    auto key = [](const Project& p, int i) { return p.key(p.drawings()[i].id); };
    auto epoch = key(a, 0);
    auto film = [](DrawingKey k) {
        Result image;
        image.key = {k, {0, 0, 80, 80}};
        image.pixels.resize(80 * 80);
        image.pixels[2] = {255, 5, 2, 255};
        return image;
    };
    auto first = film(epoch), second = film(key(b, 0));
    auto af = frames.token(first.key), bf = frames.token(second.key);
    frames.retain(first);
    frames.retain(second);
    auto at = frames.exposure(std::array{key(a, 1), epoch}, 80, 80, {80, 80, true});
    auto bt = frames.exposure(std::array{key(b, 0)}, 80, 80, {80, 80, true});
    auto white = std::make_shared<spiderui::Image>(80, 80);
    std::ranges::fill(white->rgba, 255);
    white->rgba[18] = 14;
    white->rgba[19] = 0;
    frames.publish(at, white);
    frames.publish(bt, white);
    require(frames.stats().exposures < white->rgba.size() && frames.picture(bt)->rgba == white->rgba,
            "sparse exposure lost transparent colour or retained a full sheet");
    ++epoch.generation;
    frames.observe(epoch);
    require(!frames.contains(af) && !frames.contains(at) && frames.contains(bf) && frames.contains(bt),
            "editing a secondary layer retained its old projection or removed another project");
    frames.retain(first);
    frames.publish(at, white);
    require(!frames.contains(af) && !frames.contains(at), "an out-of-order worker result revived an expired entry");
    auto updated = film(epoch);
    frames.retain(updated);
    auto next = frames.token(updated.key);
    require(frames.contains(next), "new generation was not cached");
    frames.forget_project(a);
    frames.retain(updated);
    require(!frames.contains(next) && frames.contains(bf) && frames.picture(bt)->rgba == white->rgba,
            "closing one cut affected another or a stale job repopulated the store");
    frames.forget_project(b);
    require(!frames.stats().films && !frames.stats().exposures, "last closed cut still occupies memory");
}
void sparse_record() {
    std::vector<PreviewPixel> src(97, {28, 13, 158, 255});
    src[13] = {5, 6, 7, 0};
    src[96] = {254, 70, 36, 173};
    auto packed = SparsePreview::pack(
        {reinterpret_cast<const std::uint8_t*>(src.data()), src.size() * sizeof(PreviewPixel)}, src[0]);
    Writer record;
    require(packed && packed->append_runs(record, src.size()), "sparse record not encoded");
    Reader r(record.data);
    require(SparsePreview::read_runs(r, src.size()).expand() == src, "sparse record lost colour or tail");
    auto broken = [&](auto first, auto count, auto end, std::size_t n) {
        Writer bad;
        bad.u32(0);
        bad.u64(2);
        bad.u64(first);
        bad.u64(count);
        bad.u64(end);
        bad.u64(1);
        bad.raw(Bytes(n));
        Reader reader(bad.data);
        refused([&] { (void)SparsePreview::read_runs(reader, src.size()); }, "invalid run table accepted");
    };
    broken(0, 0, 1, 8);
    broken(0, 2, 1, 12);
    broken(0, 1, 97, 8);
    broken(3, UINT64_MAX, 9, 8);
    broken(0, 3, 10, 8);
    broken(0, 1, 10, 9);
}
void package_cache(const fs::path& dir) {
    CutSpec spec;
    spec.width = spec.height = 80;
    spec.tracks = spec.drawings = 1;
    auto p = Project::create_cut(spec);
    const auto file = dir / "stored.star";
    p.finish_cut(p.publish_cut(file, ScoreBank::Derived, true).get());
    CachePolicy policy;
    policy.directory = dir / "films";
    policy.film = 1;
    FrameStore store(policy);
    auto a = Project::open(file);
    auto b = Project::open(file);
    require(a.root() != b.root(), "expected independent members");
    store.register_project(a);
    Result ink;
    ink.key = {a.key(a.active_id()), {0, 0, 80, 80}};
    ink.pixels.resize(80 * 80);
    ink.pixels[10] = {0, 93, 9, 123};
    store.retain(ink);
    store.forget_project(a);
    Result restored;
    restored.key = ink.key;
    require(!store.read(restored), "closed drawing was restored from disk");
    store.register_project(b);
    restored.key.drawing = b.key(b.active_id());
    require(store.read(restored) && restored.pixels == ink.pixels, "package member lost its disk cache on reopen");
}
void reopen(const fs::path& dir) {
    CachePolicy policy;
    policy.directory = dir / "Cache";
    policy.exposures = 1;
    policy.film = 1;
    auto doc = Project::create(64, 64, 144, 1);
    auto file = dir / "A1.dga";
    doc.save(doc.active_id(), file);
    auto saved = Project::open(file);
    auto image = picture(87);
    auto index = [](FrameStore& store, const Project& p) {
        store.register_project(p);
        return store.exposure(std::array{p.key(p.active_id())}, 80, 80, {80, 80, true});
    };
    FrameToken stored;
    {
        FrameStore cache(policy);
        stored = index(cache, saved);
        cache.publish(stored, image);
        require(cache.stats().writes == 1 && !cache.contains(stored), "oversized exposure not written");
        cache.prefetch(std::array{stored});
        wait([&] { return cache.contains(stored); });
        require(cache.picture(stored)->rgba == image->rgba && cache.stats().exposures == 0,
                "active oversized frame pin");
    }
    FrameStore later(policy);
    auto restored = Project::open(file);
    auto next = index(later, restored);
    require(stored == next && later.load_picture(next)->rgba == image->rgba, "unchanged source should reuse disk");
    auto same = dir / "other" / "A1.dga";
    fs::create_directory(same.parent_path());
    write_file_atomic(same, read_file(file));
    require(index(later, Project::open(same)) != next, "filename collision across cuts");
    auto other = make_document(64, 64, 32);
    other.dga = true;
    write_file_atomic(file, encode_cel(other));
    require(index(later, Project::open(file)) != stored, "replacement at identical path reused a stale entry");
    for (auto& d : fs::recursive_directory_iterator(policy.directory))
        if (d.is_regular_file())
            write_file_atomic(d.path(), ascii("cut off"));
    require(!later.load_picture(next), "truncated compressed cache entry is not authoritative");
}
}  // namespace
int main() {
    try {
        Temporary tmp;
        exercise(tmp.path);
        lifecycle(tmp.path);
        sparse_record();
        package_cache(tmp.path);
        reopen(tmp.path);
        std::cout << "Exposure and cel LRU, async prefetch, persistence and invalidation passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
