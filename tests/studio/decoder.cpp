#include "support.hpp"
#include "../media/player.hpp"
#include <thread>
#include "../media/decoder.hpp"
#include "../media/image.hpp"
#include "retas/document.hpp"
#include "retas/studio/project.hpp"
#include "retas/png.hpp"
#include "retas/batch_image_codec.hpp"
#include "retas/preview.hpp"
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
    auto tile = media::thumbnail(path, 40);
    require(tile.saved_preview && tile.picture->width == 13 && tile.picture->height == 6, "grid decoded a full CLIP");
    auto& rgba = pic.picture->rgba;
    require(rgba[0] == 137 && rgba[2] == 7 && rgba[3] == 128 && rgba[4 * 254] == 25 && rgba[4 * 255] == 211 &&
                rgba[4 * 256 + 3] == 0,
            "clip grid seams, opacity and placement");
    sql("UPDATE Layer SET LayerComposite=3 WHERE MainId=10;");
    pack();
    pic = media::decode_image(path);
    require(pic.picture && !pic.saved_preview && pic.picture->width == 257 && pic.picture->height == 2 &&
                pic.picture->rgba[3] == 128 && pic.picture->rgba[4 * 255] == 211,
            "a blend mode dropped the CLIP preview to thumbnail resolution");
    sql("UPDATE Layer SET LayerComposite=999 WHERE MainId=10;");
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
// Two one-pixel paint layers overlap inside a half-opacity folder. The
// top one has a black mask over its second pixel. No app-specific data.
void psd_reference(const fs::path& directory, int bits = 8, bool effects = false) {
    using namespace retas;
    Writer header;
    header.raw(ascii("8BPS"));
    header.u16(1);
    header.data.resize(12);
    header.u16(3);
    header.u32(1);
    header.u32(2);
    header.u16(bits);
    header.u16(3);
    header.u32(0);
    header.u32(0);
    Writer rows, pixels;
    rows.u16(7);
    auto record = [&](std::string name, unsigned section, unsigned shade, unsigned opacity, bool hidden, bool mask) {
        // A hidden alpha-locked layer extends one pixel to the left of
        // the paper. Its outside pixel must survive edits on another layer.
        rows.i32(0);
        rows.i32(hidden && !section ? -1 : 0);
        rows.i32(section ? 0 : 1);
        rows.i32(section ? 0 : hidden ? 1 : 2);
        rows.u16(section ? 0 : mask ? 5 : 4);
        if (!section) {
            for (int c = 0; c != (mask ? 5 : 4); ++c) {
                rows.u16(c == 4 ? 65534 : c == 3 ? 65535 : c);
                rows.u32(2 + 2 * (bits / 8));
                pixels.u16(0);
                auto channel = [&](bool on) {
                    if (bits == 8)
                        pixels.u8(on ? 255 : 0);
                    else
                        pixels.u16(on ? 65535 : 0);
                };
                channel(c == 3 || c == 4 || c == int(shade));
                channel(c == 3 || c == int(shade));
            }
        }
        rows.raw(ascii("8BIMnorm"));
        rows.u8(opacity);
        rows.u8(0);
        rows.u8(hidden ? 3 : 0);
        rows.u8(0);
        Writer extra;
        extra.u32(mask ? 20 : 0);
        if (mask) {
            for (int n : {0, 0, 1, 2})
                extra.u32(n);
            extra.u32(0);
        }
        extra.u32(0);
        extra.u8(unsigned(name.size()));
        extra.raw(ascii(name));
        while (extra.data.size() % 4)
            extra.u8(0);
        if (section) {
            extra.raw(ascii("8BIMlsct"));
            extra.u32(4);
            extra.u32(section);
        }
        if (effects && name == "red") {
            extra.raw(ascii("8BIMTySh"));
            extra.u32(4);
            extra.u32(1);
        }
        rows.section(extra.data);
    };
    record("end", 3, 0, 255, true, false);
    record("end", 3, 0, 255, true, false);
    record("red", 0, 0, 255, false, false);
    record("blue", 0, 2, 255, false, true);
    record("green", 0, 1, 255, true, false);
    record("inner", 2, 0, 128, false, false);
    record("outer", 1, 0, 255, false, false);
    rows.raw(pixels.data);
    Writer table;
    table.section(rows.data);
    header.section(table.data);
    header.u16(0);
    for (auto value : {0, 255, 0, 0, 255, 0}) {
        header.u8(value);
        if (bits == 16)
            header.u8(value);
    }
    const auto file = directory / "groups.psd";
    write_file_atomic(file, header.data);
    const auto catalog = media::layer_catalog(file);
    require(catalog.items.size() == 5 && catalog.items[0].folder && catalog.items[1].folder &&
                catalog.items[2].level == 2 && !catalog.items[2].visible && catalog.items.back().id == 3,
            "PSD folder hierarchy");
    const auto outer = media::reference_layer(file, 7);
    require(outer->width == 2 && outer->height == 1 && outer->rgba[2] == 255 && outer->rgba[3] == 128 &&
                outer->rgba[4] == 255 && outer->rgba[6] == 0 && outer->rgba[7] == 128,
            "nested PSD group mask, stack order and opacity");
    auto hidden = media::reference_layer(file, 5);
    require(hidden->rgba[1] == 255 && hidden->rgba[3] == 255, "isolating a hidden PSD layer");
    auto blue = media::reference_layer(file, 4);
    require(blue->rgba[2] == 255 && blue->rgba[3] == 255 && !blue->rgba[7], "isolating a masked PSD layer");
    refused([&] { media::reference_layer(file, 1); }, "PSD divider was selectable");
    OpenOptions options;
    options.decode_picture = media::editable_document;
    auto opened = Project::open(file, options);
    const auto& drawing = opened.active().document->data;
    require(opened.editable() && !opened.sheet() && opened.simplified_picture() == effects &&
                drawing.layers.size() == 3 && drawing.layers[0].common.depth == bits * 4 &&
                drawing.layers[0].planes[0].raster->depth == bits * 4 && drawing.groups.size() == 2 &&
                drawing.groups.at(1).parent == drawing.groups.at(0).id &&
                drawing.layers.back().appearance.group == drawing.groups.at(1).id &&
                !drawing.layers.back().common.flags[1] && drawing.layers[1].planes[0].raster->pixel(1, 0).b == 65535,
            "PSD direct open lost editable channels or folder hierarchy");
    auto rendered = PreviewScene(drawing).render_layers({0, 0, 2, 1});
    const auto r = rendered.pixel(1, 0), b = rendered.pixel(0, 0);
    require(r.r == 255 && b.b == 255 && r.a >= 126 && r.a <= 129 && b.a >= 126 && b.a <= 129,
            "PSD editable composite lost folder opacity, mask, or hidden state");
    if (effects) {
        require(opened.picture_target().extension() == ".spider",
                "unsupported Photoshop content was writable in place");
        refused([&] { (void)opened.publish_psd().get(); }, "overwrote a PSD with unrepresented live effects");
    } else {
        auto working = Project::open(file, options);
        auto other = Project::open(file, options);
        const auto edit = bits == 16 ? Pixel{245, 35678, 65433, 65535} : Pixel::rgba8(2, 100, 229);
        working.active().document->transact("paint", [&](auto& data) {
            data.layers[0].planes[0].raster->set_pixel(1, 0, edit);
            data.layers[0].common.name = encode_native_preference_text("原画", options.encoding);
        });
        working.finish_cut(working.publish_psd().get());
        require(!working.modified() && working.active().document->can_undo(), "lost the PSD save point or undo");
        auto result = Project::open(file, options);
        auto& reopened = result.active().document->data;
        require(!result.simplified_picture() && reopened.groups.size() == 2 && reopened.layers.size() == 3 &&
                    reopened.layers[0].planes[0].raster->pixel(1, 0) == edit && reopened.layers[1].appearance.mask &&
                    !reopened.layers[1].appearance.coverage(1, 0) &&
                    reopened.layers[1].appearance.coverage(0, 0) == 255 && reopened.groups[1].opacity == 50 &&
                    !reopened.layers[2].common.flags[1] &&
                    decode_native_preference_text(reopened.layers[0].common.name, options.encoding) == "原画",
                "PSD save lost native layers, mask, visibility, opacity, name or channel precision");
        const auto current = read_file(file);
        const auto& outside = reopened.layers[2];
        require(outside.appearance.lock_alpha && outside.common.x == -1 && outside.common.width == 3 &&
                    outside.planes.front().raster->pixel(0, 0) == Pixel::rgba8(0, 255, 0) &&
                    psd_layers(current)[4].x == -1,
                "in-place save clipped an off-paper pixel or cleared the alpha lock");
        refused([&] { (void)other.publish_psd().get(); }, "stale PSD window overwrote a more recent save");
        require(read_file(file) == current, "stale PSD save changed the file");
        write_file_atomic(file, header.data);
    }
    auto saved = directory / (effects ? "groups-live.cel" : bits == 16 ? "groups-16.cel" : "groups-8.cel");
    opened.save(opened.active_id(), saved);
    auto q = Project::open(saved);
    require(q.active().document->data.groups.size() == 2 && q.active().document->data.layers.size() == 3 &&
                read_file(file) == header.data,
            "PSD original changed or groups lost during save");
}
void open_rgb_images(const fs::path& directory) {
    using namespace retas;
    auto page = make_document(64, 40);
    auto& raster = *page.active_plane()->raster;
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 64; ++x)
            raster.set_pixel(x, y, Pixel::rgba8(241, 81, 58));
    page.active_plane()->pixels_changed = true;
    auto codecs = default_batch_image_codecs();
    for (const auto* ext : {"png", "jpg", "tiff"}) {
        auto* codec = codecs.find(ext);
        require(codec && codec->encode, "RGB writer unavailable");
        auto file = directory / ("RGB." + std::string(ext));
        auto bytes = codec->encode(ext, page, {}, {});
        write_file_atomic(file, bytes);
        OpenOptions options;
        options.decode_picture = media::editable_document;
        auto opened = Project::open(file, options);
        auto& doc = *opened.active().document;
        require(!opened.sheet() && opened.editable() && doc.path.empty() && !doc.data.dga &&
                    doc.data.layers.size() == 1 && doc.data.active_plane()->raster &&
                    doc.data.active_plane()->raster->width == 64 && doc.data.active_plane()->raster->height == 40 &&
                    doc.data.active_plane()->raster->depth == 32,
                "not editable RGB");
        const auto color = doc.data.active_plane()->raster->pixel(30, 20);
        require(color.a == 65535 && color.r > 58000 && color.g < 25000 && color.b < 18000,
                "RGB channels swapped or lost");
        doc.transact("test",
                     [](auto& data) { data.active_plane()->raster->set_pixel(20, 20, Pixel::rgba8(8, 3, 99)); });
        require(doc.can_undo() && read_file(file) == bytes, "ordinary painting modified the source image");
    }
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
    require(info.audio && !info.video() && std::lround(info.seconds * rate) == count, "PCM duration and track layout");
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
        require(frames->serial == clock.serial && frames->revision == timeline.revision() && frames->fps == clock.fps &&
                    frames->frame == at && frames->error.empty(),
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

    // Two simultaneous trims of the same file must advance independently.
    // A rewind to an already displayed pair is served in the posting tick.
    video.start = 0;
    video.trim = 0;
    require(timeline.update(video), "reset first trim");
    auto second = video;
    second.trim = 24;
    second.id = timeline.add(second);
    clock.fps = 24;
    clock.prefetch_frames = 0;
    clock.prefetch_bytes = 6 * 320 * 192 * 4;
    auto pair = [&](std::size_t f, bool immediate = false) {
        clock.frame = f;
        player.update(clock, timeline);
        std::string error;
        auto img = player.poll(error);
        if (immediate)
            require(bool(img), "cached pair delayed after rewind");
        auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!img && std::chrono::steady_clock::now() < until) {
            std::this_thread::yield();
            img = player.poll(error);
        }
        require(img && img->frame == f && img->revision == timeline.revision() && img->error.empty() &&
                    img->pictures.size() == 2,
                "incomplete or stale reference pair");
        return img;
    };
    auto first_pair = pair(3);
    auto red = [&](const auto& p) {
        auto* px = p->rgba.data() + (320 * 48 + 160) * 4;
        return px[0] > px[2];
    };
    require(red(first_pair->pictures.at(video.id)) && !red(first_pair->pictures.at(second.id)),
            "two trims shared a decoder position");
    pair(9);
    require(pair(3, true) == first_pair, "rewind decoded the pair a second time");
    std::string media_error;
    require(player.poll(media_error, true) == first_pair, "lost the current pair after view invalidation");
    second.trim = 0;
    require(timeline.update(second), "second trim unchanged");
    require(red(pair(3)->pictures.at(second.id)), "changed trim kept cached picture");
}
// Optional local CSP document. Exercise the same decoder used by the
// canvas and audio mixer without retaining or changing the source file.
void clip_sources(const fs::path& file) {
    auto project = Project::open(file);
    require(project.clip_file() && !project.modified() && !project.media().incomplete(), "incomplete CLIP import");
    std::cout << utf8(file.filename()) << " drawings=" << project.drawings().size()
              << " media=" << project.media().all_tracks().size() << '\n';
    if (project.active_id()) {
        const auto& d = project.active().document->data;
        std::cout << "  layers=" << d.layers.size() << " active=" << d.current_layer + 1;
        for (const auto& layer : d.layers)
            std::cout << ' ' << std::string(layer.common.name.begin(), layer.common.name.end()) << '('
                      << layer.planes.size() << (layer.common.flags[1] ? ")" : " hidden)");
        std::cout << '\n';
    }
    for (std::size_t i = 0; i < project.timeline_count(); ++i) {
        project.select_timeline(i);
        const auto fps = project.frame_rate();
        const auto& g = project.sheet()->data().general;
        const auto bank = project.timeline_info(i).bank;
        const auto track = std::size_t(g.current_layer);
        std::size_t blanks = 0, changes = 0;
        std::optional<DrawingId> previous;
        for (int f = 0; f < project.frame_count(); ++f) {
            const auto id = project.resolve(bank, track, f);
            project.seek(bank, track, f);
            require(project.blank() == !id && (!id || project.active_id() == *id), "incorrect current exposure");
            blanks += !id;
            changes += previous != id;
            previous = id;
        }
        std::cout << "  page=" << i << " frames=" << project.frame_count() << " track=" << track << " blank=" << blanks
                  << " transitions=" << changes << '\n';
        for (const auto& clip : project.media().tracks()) {
            auto decoder = media::open(clip.file);
            const auto& info = decoder->info();
            require((!clip.info.audio || info.audio) && (!clip.info.video() || info.video()), "wrong media stream");
            std::cout << "  " << utf8(clip.file.extension()) << " trim=" << clip.trim << " start=" << clip.start
                      << " source=" << info.seconds << "s opacity=" << clip.opacity << " rect=" << clip.x << ','
                      << clip.y << ',' << clip.width << ',' << clip.height;
            double peak = 0.;
            for (auto frame : {0, project.frame_count() / 2, project.frame_count() - 1, 1}) {
                auto seconds = clip.position(frame, fps, clip.info.audio);
                if (!seconds)
                    continue;
                std::cout << " f" << frame << "=" << *seconds;
                if (clip.info.video()) {
                    auto image = decoder->video(*seconds);
                    require(image && image->width == info.width && image->height == info.height, "bad movie seek");
                }
                if (clip.info.audio) {
                    std::array<float, 8192> samples{};
                    decoder->audio(std::llround(*seconds * media::rate), samples);
                    for (auto s : samples) {
                        require(std::isfinite(s), "invalid sound sample");
                        peak = std::max(peak, std::abs(double(s)));
                    }
                }
            }
            if (clip.info.audio)
                std::cout << " peak=" << peak;
            std::cout << '\n';
        }
    }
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
}  // namespace
int main(int argc, char** argv) {
    try {
        Temporary temp;
        clip_reference(temp.path);
        psd_reference(temp.path);
        psd_reference(temp.path, 16);
        psd_reference(temp.path, 8, true);
        open_rgb_images(temp.path);
        std::cout << "Layered PSD, RGB PNG/JPEG/TIFF and CLIP image tests passed" << std::endl;
        if (argc == 2 && std::string_view(argv[1]) == "--images")
            return 0;
        wave(temp.path);
        std::cout << "stereo PCM seek, tail and rejection passed\n";
        for (int i = 1; i < argc; ++i) {
            if (std::string_view(argv[i]) == "--clip" && i + 1 < argc) {
                clip_sources(fs::absolute(path_of(argv[++i])));
                continue;
            }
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
