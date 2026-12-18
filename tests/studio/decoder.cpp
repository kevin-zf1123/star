#include "support.hpp"
#include "../media/player.hpp"
#include <thread>
#include "../media/decoder.hpp"
#include "../media/image.hpp"
#include "retas/document.hpp"
#include "retas/png.hpp"
#include <zlib.h>
#if defined(_WIN32) && defined(_MSC_VER)
#include <winsqlite/winsqlite3.h>
#else
#include <sqlite3.h>
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>

using namespace retas::studio;
namespace {
// Build a two-tile reference separate from any user's artwork. The second
// tile has only one visible column. Offsets cause clipping on the left.
void clip_reference(const fs::path& directory) {
    using namespace retas;
    auto key = ascii("extrnlid01234567890123456789012345678901");
    Writer grid;
    grid.data.resize(16);
    auto word = [](Writer& w, std::string_view name) {
        w.u32(std::uint32_t(name.size()));
        for (auto c : name)
            w.u16(c);
    };
    word(grid, "Parameter");
    for (auto n : {257, 2, 2, 1, 33, 1, 4, 5})
        grid.u32(n);
    Writer blocks;
    constexpr int plane = 256 * 256;
    for (int i = 0; i < 2; ++i) {
        Bytes pixels(5 * plane, 0);
        auto set = [&](int x, int y, std::uint8_t r, std::uint8_t a) {
            auto at = x + y * 256;
            pixels[at] = a;
            pixels[plane + 4 * at] = 7;
            pixels[plane + 4 * at + 2] = r;
        };
        if (!i) {
            set(0, 0, 245, 255);
            set(1, 0, 137, 128);
            set(255, 0, 25, 255);
        } else {
            set(0, 0, 211, 255);
            set(1, 0, 22, 255);
        }
        auto count = compressBound(pixels.size());
        Bytes buffer(count, 0);
        require(compress(buffer.data(), &count, pixels.data(), pixels.size()) == Z_OK, "compress test block");
        buffer.resize(count);
        Writer block, packed(Endian::Little);
        word(block, "BlockDataBeginChunk");
        for (auto n : {i, 5 * plane, 256, 256, 1})
            block.u32(n);
        packed.u32(std::uint32_t(count));
        packed.raw(buffer);
        block.section(packed.data);
        word(block, "BlockDataEndChunk");
        blocks.u32(std::uint32_t(block.data.size() + 4));
        blocks.raw(block.data);
    }
    Writer ext;
    ext.u64(key.size());
    ext.raw(key);
    ext.u64(blocks.data.size());
    ext.raw(blocks.data);
    auto dbfile = directory / "test.db";
    auto path = directory / "raster.clip";
    sqlite3* db{};
    require(sqlite3_open(utf8(dbfile).c_str(), &db) == SQLITE_OK, "create test database");
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> owner(db, sqlite3_close);
    auto sql = [&](const char* query) {
        require(sqlite3_exec(db, query, nullptr, nullptr, nullptr) == SQLITE_OK, "test image metadata");
    };
    sql("CREATE TABLE Canvas(MainId,CanvasWidth,CanvasHeight,CanvasRootFolder);"
        "INSERT INTO Canvas VALUES(1,257,2,9);"
        "CREATE TABLE "
        "Layer(MainId,CanvasId,LayerFirstChildIndex,LayerRenderMipmap,LayerType,LayerOffsetX,LayerComposite);"
        "INSERT INTO Layer VALUES(9,1,10,0,0,0,0),(10,1,0,42,1,-1,0);"
        "CREATE TABLE Mipmap(MainId,BaseMipmapInfo); INSERT INTO Mipmap VALUES(42,43);"
        "CREATE TABLE MipmapInfo(MainId,Offscreen); INSERT INTO MipmapInfo VALUES(43,44);"
        "CREATE TABLE Offscreen(MainId,Attribute,BlockData); CREATE TABLE CanvasPreview(ImageData);");
    auto insert = [&](const char* query, std::initializer_list<const Bytes*> fields) {
        sqlite3_stmt* raw{};
        require(sqlite3_prepare_v2(db, query, -1, &raw, nullptr) == SQLITE_OK, "prepare test raster");
        const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(raw, sqlite3_finalize);
        int i = 0;
        for (auto* bytes : fields)
            require(sqlite3_bind_blob(raw, ++i, bytes->data(), int(bytes->size()), SQLITE_STATIC) == SQLITE_OK,
                    "bind test raster");
        require(sqlite3_step(raw) == SQLITE_DONE, "populate test raster");
    };
    insert("INSERT INTO Offscreen VALUES(44,?,?)", {&grid.data, &key});
    auto preview = encode_png(Raster(13, 6));
    insert("INSERT INTO CanvasPreview VALUES(?)", {&preview});
    auto pack = [&] {
        auto metadata = read_file(dbfile);
        Writer file;
        file.raw(ascii("CSFCHUNK"));
        file.u64(24 + 16 + ext.data.size() + 16 + metadata.size());
        file.u64(24);
        file.raw(ascii("CHNKExta"));
        file.u64(ext.data.size());
        file.raw(ext.data);
        file.raw(ascii("CHNKSQLi"));
        file.u64(metadata.size());
        file.raw(metadata);
        write_file_atomic(path, file.data);
    };
    pack();
    auto pic = media::decode_image(path);
    require(pic.picture && !pic.saved_preview && pic.picture->width == 257 && pic.picture->height == 2,
            "full embedded resolution");
    auto& rgba = pic.picture->rgba;
    require(rgba[0] == 137 && rgba[2] == 7 && rgba[3] == 128 && rgba[4 * 254] == 25 && rgba[4 * 255] == 211 &&
                rgba[4 * 256 + 3] == 0,
            "clip grid seams, opacity and placement");
    sql("UPDATE Layer SET LayerComposite=3 WHERE MainId=10;");
    pack();
    pic = media::decode_image(path);
    require(pic.picture && pic.saved_preview && pic.picture->width == 13 && pic.picture->height == 6,
            "visible preview fallback");
    sql("UPDATE Layer SET LayerFirstChildIndex=9 WHERE MainId=10;");
    pack();
    refused([&] { media::decode_image(path); }, "cyclic layer hierarchy was accepted");
    fs::resize_file(path, 30);
    refused([&] { media::decode_image(path); }, "truncated CLIP file was accepted");
}
void wave(const fs::path& directory) {
    const auto file = directory / fs::path(u8"音声 01.wav");
    constexpr int rate = media::rate, count = rate * 2, bytes = count * 4;
    std::ofstream f(file, std::ios::binary);
    auto le = [&](std::uint32_t value, int n = 4) {
        for (int i = 0; i < n; ++i)
            f.put(char(value >> (8 * i)));
    };
    f.write("RIFF", 4);
    le(bytes + 36);
    f.write("WAVEfmt ", 8);
    le(16);
    le(1, 2);
    le(2, 2);
    le(rate);
    le(rate * 4);
    le(4, 2);
    le(16, 2);
    f.write("data", 4);
    le(bytes);
    for (int i = 0; i < count; ++i) {
        le(i < rate ? 16384 : -8192, 2);
        le(i < rate ? -8192 : 16384, 2);
    }
    f.close();
    require(f.good(), "write stereo test");
    const auto info = media::inspect(file);
    require(info.audio && !info.video() && std::lround(info.seconds * rate) == count,
            "PCM duration and track layout");
    auto reader = media::open(file);
    require(!reader->video(0), "audio-only media has no picture");
    auto expect = [&](std::int64_t start) {
        std::array<float, 256> samples;
        samples.fill(1);
        reader->audio(start, samples);
        for (int i = 0; i < 128; ++i) {
            auto at = start + i;
            const auto left = at >= count ? 0.f : at < rate ? .5f : -.25f;
            const auto right = at >= count ? 0.f : at < rate ? -.25f : .5f;
            require(samples[i * 2] == left && samples[i * 2 + 1] == right, "PCM sample or channel changed on seek");
        }
    };
    expect(0);
    expect(128);
    expect(rate - 17);
    expect(rate + 111);
    expect(54);
    expect(count - 33);
    expect(count);
    std::ofstream(file.parent_path() / "bad.mov", std::ios::binary) << "invalid";
    refused([&] { media::inspect(directory / "bad.mov"); }, "invalid media accepted");
}
void audio_track(const fs::path& file) {
    auto d = media::open(file);
    auto info = d->info();
    require(info.audio && !info.video() && info.seconds > 1.5, "missing test sound");
    for (auto i : {0, 1, 0}) {
        std::array<float, 4096> out{};
        d->audio(i * media::rate + media::rate / 4, out);
        std::array<double, 2> sums{};
        for (std::size_t n = 0; n < out.size(); ++n)
            sums[n % 2] += std::abs(out[n]);
        require(sums[i] > sums[1 - i], "wrong channel after audio-only seek");
    }
}
void paired_transport(const fs::path& file) {
    MediaTimeline timeline;
    MediaClip video;
    video.file = file;
    video.name = utf8(file.filename());
    video.info = media::inspect(file);
    video.start = 3;
    video.trim = 1;
    video.muted = true;
    video.id = timeline.add(video);
    media::Player player([] {});
    media::Transport clock;
    clock.serial = 11;
    clock.playing = true;
    clock.loop = true;
    clock.first = 0;
    clock.last = 53;
    clock.fps = 24;
    clock.prefetch_bytes = 320 * 192 * 4;
    auto expect = [&](std::size_t at) {
        clock.frame = at;
        player.update(clock, timeline);
        auto start = std::chrono::steady_clock::now();
        std::shared_ptr<const media::VideoFrames> frames;
        std::string error;
        while (!(frames = player.poll(error))) {
            if (!error.empty())
                throw std::runtime_error(error);
            if (std::chrono::steady_clock::now() - start > std::chrono::seconds(15))
                throw std::runtime_error("reference video decode timeout");
            std::this_thread::yield();
        }
        require(frames->serial == clock.serial && frames->revision == timeline.revision() &&
                    frames->fps == clock.fps && frames->frame == at && frames->error.empty(),
                "stale video survived a seek, rate or track change");
        const auto seconds = video.at(at, clock.fps);
        if (!seconds) {
            require(frames->pictures.empty(), "video was shown before its start or after its end");
            return;
        }
        const auto& pic = frames->pictures.at(video.id);
        auto channel = pic->rgba.data() + (320 * 48 + 160) * 4;
        require(*seconds < 1 ? channel[0] > channel[2] : channel[2] > channel[0],
                "prefetched reference crossed the source boundary early");
    };
    for (auto i : {0, 1, 2, 3, 4, 24, 25, 26, 27, 47, 49, 50, 53, 0, 26, 1})
        expect(i);
    for (auto i : {26, 11, 28, 9, 46, 7, 35, 21, 33, 5}) {
        clock.frame = i;
        player.update(clock, timeline);
    }
    expect(24);
    clock.playing = false;
    expect(25);
    clock.fps = 12;
    expect(25);
    video.start = 25;
    require(timeline.update(video), "media offset did not change");
    expect(25);
    clock.serial = 12;
    expect(26);
}
// Optional two-second, 24 fps caller-supplied test strip. An upper red/blue
// switch and left/right audio switch at t=1, lower half remains green.
void strip(const fs::path& file) {
    auto reader = media::open(file);
    auto info = reader->info();
    require(info.video() && info.audio && info.width == 320 && info.height == 192, "movie source tracks");
    const auto frame = [&](int i) {
        auto picture = reader->video(i / 24.);
        require(picture && picture->width == 320 && picture->height == 192, "missing video frame");
        const auto* top = picture->rgba.data() + (48 * 320 + 160) * 4;
        const auto* bottom = picture->rgba.data() + (144 * 320 + 160) * 4;
        require(bottom[1] > bottom[0] && bottom[1] > bottom[2] && bottom[3] == 255, "movie scanline orientation");
        require(top[3] == 255 && (i < 24 ? top[0] > top[2] : top[2] > top[0]), "movie frame timing or color");
    };
    for (int i = 0; i < 48; ++i)
        frame(i);
    for (int i : {27, 9, 46, 0, 24, 23, 26, 12})
        frame(i);
    for (int channel : {0, 1, 0}) {
        std::array<float, 8192> pairs{};
        reader->audio(channel * media::rate + media::rate / 4, pairs);
        std::array<double, 2> level{};
        for (std::size_t i = 0; i < pairs.size(); ++i)
            level[i % 2] += std::abs(pairs[i]);
        require(level[channel] > level[1 - channel], "movie audio follows source time");
    }
}
} // namespace
int main(int argc, char** argv) {
    try {
        Temporary temp;
        clip_reference(temp.path);
        wave(temp.path);
        std::cout << "stereo PCM seek, tail and rejection passed\n";
        for (int i = 1; i < argc; ++i) {
            if (std::string_view(argv[i]) == "--audio" && i + 1 < argc) {
                auto file = fs::absolute(path_of(argv[++i]));
                audio_track(file);
                std::cout << utf8(file.extension()) << " audio seek passed\n";
                continue;
            }
            auto path = fs::absolute(path_of(argv[i]));
            if (fs::is_directory(path)) {
                unsigned missing{};
                for (auto& entry : fs::directory_iterator(path)) {
                    if (!media::image_extension(entry.path()))
                        continue;
                    try {
                        auto pic = media::decode_image(entry.path()).picture;
                        require(pic && pic->width > 0 && pic->height > 0, "invalid image");
                        std::cout << entry.path().extension().string() << " " << pic->width << "x" << pic->height
                                  << '\n';
                    } catch (const std::exception& e) {
                        std::cerr << entry.path().extension().string() << " " << e.what() << '\n';
                        ++missing;
                    }
                }
                require(missing == 0, "failed to decode input image");
            } else {
                strip(path);
                paired_transport(path);
                std::cout << "synchronized movie and audio seek passed\n";
            }
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
