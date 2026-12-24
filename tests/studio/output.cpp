#include "support.hpp"
#include "interchange.hpp"
#include "display.hpp"
#include "../media/bake.hpp"
#include "../media/psd_preview.hpp"
#include "retas/layer_plane.hpp"
#include "retas/batch_image_codec.hpp"
#include "../media/movie_writer.hpp"
#include "finish_export.hpp"
#include "../project/package.hpp"
#include "retas/studio/project.hpp"
#include <webp/demux.h>
#include <iostream>
#include <algorithm>
using namespace retas;
using namespace retas::studio;
namespace {
void animations(const fs::path& dir) {
    using namespace media;
    MovieSpec spec{193, 117, 24, 12};
    spec.output.width = 152;
    spec.output.height = 94;
    spec.output.lossless = true;
    for (auto type : {MovieFormat::Gif, MovieFormat::WebP, MovieFormat::APng}) {
        auto file = dir / ("Animation" + std::string(movie_extension(type)));
        auto sink = movie_writer(file, type, spec, {});
        Bytes rgba(193 * 117 * 4, 255);
        for (unsigned i = 0; i < spec.count; ++i) {
            if (i % 3 == 0)
                for (unsigned j = 0; j < rgba.size() / 4; ++j) {
                    auto x = j % 193, y = j / 193;
                    rgba[4 * j] = std::uint8_t(x + y + i * 15);
                    rgba[4 * j + 1] = std::uint8_t((x / 19) * 18);
                    rgba[4 * j + 2] = std::uint8_t(210 - y + i * 3);
                    rgba[4 * j + 3] = x < 9 ? 0 : 255;
                }
            sink->append(rgba, i % 3 != 0);
        }
        sink->finish();
        sink.reset();
        auto bytes = read_file(file);
        require(bytes.size() > 128, "empty animation");
        if (type == MovieFormat::Gif) {
            Reader h(bytes, Endian::Little);
            require(h.bytes(6) == ascii("GIF89a") && h.u16() == 152 && h.u16() == 94 && bytes.back() == 0x3b,
                    "GIF header or trailer");
        } else if (type == MovieFormat::APng) {
            Reader h(bytes);
            h.take(16);
            require(h.u32() == 152 && h.u32() == 94, "APNG frame geometry");
            h.take(13);
            require(h.bytes(4) == ascii("acTL") && h.u32() == 4, "APNG holds");
        } else {
            WebPData data{bytes.data(), bytes.size()};
            auto* decoder = WebPAnimDecoderNew(&data, nullptr);
            require(decoder, "WebP not decodable");
            WebPAnimInfo info{};
            require(WebPAnimDecoderGetInfo(decoder, &info) && info.frame_count == 4 && info.canvas_width == 152 &&
                        info.canvas_height == 94,
                    "WebP size or timing");
            std::uint8_t* p{};
            int t = 0;
            while (WebPAnimDecoderHasMoreFrames(decoder))
                require(WebPAnimDecoderGetNext(decoder, &p, &t) && p && p[3] == 0, "WebP alpha");
            require(t == 500, "WebP cumulative timing");
            WebPAnimDecoderDelete(decoder);
        }
    }
}
void sampling() {
    const Bytes rgba{255, 0, 0, 255, 0, 0, 255, 0};
    for (auto f : {media::ScaleFilter::Linear, media::ScaleFilter::Cubic, media::ScaleFilter::Area,
                   media::ScaleFilter::Lanczos, media::ScaleFilter::Mitchell}) {
        auto small = media::resize_rgba(rgba, 2, 1, 1, 1, f);
        require(small.size() == 4 && small[0] == 255 && small[2] == 0 && small[3] >= 127 && small[3] <= 128,
                "resizing pulled color from transparent neighbor");
    }
    auto large = media::resize_rgba(rgba, 2, 1, 4, 1, media::ScaleFilter::Nearest);
    require(large[0] == 255 && large[4] == 255 && large[10] == 255 && large[14] == 255, "nearest replication");
}
void packed_rows() {
    // Non-power-of-two dimensions cross both RLE packet and tile edges.
    constexpr int width = 775, height = 199;
    still::Result frame{width, height, 144, Bytes(width * height * 4)};
    auto raster = Raster(width, height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            auto at = 4 * (std::size_t(y) * width + x);
            unsigned v = unsigned((x < 129 || (x >= 255 && x < 512) ? 0 : x) + y) & 255;
            frame.rgba[at] = std::uint8_t(v);
            frame.rgba[at + 1] = std::uint8_t(255 - v);
            frame.rgba[at + 2] = std::uint8_t(y);
            frame.rgba[at + 3] = std::uint8_t(y % 3 ? 255 : x % 256);
            raster.set_pixel(x, y, Pixel::rgba8(v, 255 - v, y, frame.rgba[at + 3]));
        }
    still::Options options;
    options.format = still::Format::Tga;
    for (bool alpha : {false, true})
        for (bool rle : {false, true}) {
            options.alpha = alpha;
            options.rle = rle;
            auto data = still::encode(frame, options);
            auto native = encode_tga(raster, {rle, alpha ? 32 : 24});
            if (alpha)
                native.at(17) = 8;
            require(data == native, "packed and tiled TGA paths disagree");
            auto read = decode_tga(data, TgaPacketPolicy::Continuous);
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x) {
                    auto expected = raster.pixel(x, y);
                    if (!alpha)
                        expected.a = 65535;
                    require(read.pixel(x, y) == expected, "TGA row extent, color or alpha");
                }
        }
    options.format = still::Format::WebP;
    options.lossless = true;
    options.alpha = true;
    auto data = still::encode(frame, options);
    int w = 0, h = 0;
    auto raw = WebPDecodeRGBA(data.data(), data.size(), &w, &h);
    std::unique_ptr<std::uint8_t, decltype(&WebPFree)> pixels(raw, WebPFree);
    require(raw && w == width && h == height && std::equal(frame.rgba.begin(), frame.rgba.end(), raw),
            "lossless WebP lost hidden color");
}
void jpeg_profile() {
    still::Result frame{19, 17, 300, Bytes(19 * 17 * 4, 204), ICC(3144, 0x53)};
    still::Options opts;
    opts.format = still::Format::Jpeg;
#if defined(STAR_TEST_ICC_PROFILES)
    frame.profile = stock_profile(StockProfile::DisplayP3);
#endif
    const auto codecs = default_batch_image_codecs();
    const auto* jpg = codecs.find("jpg");
    require(jpg && jpg->decode && !frame.profile.empty(), "no JPEG profile fixture");
    auto check = [&] {
        const auto bytes = still::encode(frame, opts);
        auto decoded = jpg->decode("jpg", bytes, {});
        require(decoded.data.base.width() == frame.width && decoded.data.base.height() == frame.height,
                "JPEG profile broke the quantization table");
        Reader in(bytes);
        require(in.u16() == 0xffd8 && in.u16() == 0xffe0, "JPEG JFIF header");
        auto jfif = in.take(in.u16() - 2);
        require(jfif.size() >= 14 && jfif[7] == 1 && jfif[8] == 1 && jfif[9] == 44 && jfif[10] == 1 && jfif[11] == 44,
                "JPEG print density is not 300 dpi");
        ICC rebuilt;
        unsigned blocks = 0, sequence = 0;
        while (rebuilt.size() < frame.profile.size()) {
            require(in.u16() == 0xffe2, "JPEG profile must start at a marker boundary");
            Reader record(in.take(in.u16() - 2));
            require(record.bytes(11) == ascii("ICC_PROFILE") && !record.u8() && record.u8() == ++sequence,
                    "JPEG ICC sequence");
            auto total = record.u8();
            if (sequence == 1)
                blocks = total;
            require(total == blocks && record.remaining() > 0, "missing JPEG profile part");
            auto section = record.take(record.remaining());
            rebuilt.insert(rebuilt.end(), section.begin(), section.end());
        }
        require(blocks == sequence && rebuilt == frame.profile && in.u8() == 0xff, "JPEG ICC bytes changed");
    };
    check();
    // Exercise more than one APP2 block. The JPEG decoder treats the
    // profile as opaque application data.
    frame.profile.resize(150000, 0x79);
    check();
    frame.profile.clear();
    check();
}
void pictures(const fs::path& dir) {
    still::Source source;
    auto& doc = source.drawing;
    doc = make_document(513, 513);
    auto& raster = *doc.active_plane()->raster;
    raster.set_pixel(5, 7, Pixel::rgba8(25, 76, 99));
    raster.set_pixel(497, 501, Pixel::rgba8(255, 255, 0));
    doc.layers[0].appearance.effects.nodes.push_back(fx::make(fx::Op::Invert));
    still::Options opts;
    auto rendered = still::process(source, opts);
#ifdef STAR_TEST_ICC_PROFILES
    for (unsigned profile = 1; profile <= 5; ++profile) {
        auto target = opts;
        target.profile = profile;
        target.embed = true;
        auto tagged = still::process(source, target);
        require(!tagged.profile.empty() && inspect_icc(tagged.profile) == ProfileSpace::RGB &&
                    tagged.profile == stock_profile(StockProfile(profile - 1)) && tagged.rgba[3] == 0 &&
                    tagged.rgba[4 * (7 * 513 + 5) + 3] == 255,
                "stock output profile or alpha mismatch");
        target.embed = false;
        auto untagged = still::process(source, target);
        require(untagged.profile.empty() && tagged.rgba == untagged.rgba, "disabling ICC changed the conversion");
        if (profile > 1)
            require(tagged.rgba != rendered.rgba, "RGB primaries were assigned without a transform");
    }
#endif
    auto offset = 4 * (7 * 513 + 5);
    require(rendered.rgba[offset] == 230 && rendered.rgba[offset + 1] == 179 && rendered.rgba[offset + 2] == 156 &&
                rendered.rgba[offset + 3] == 255 && rendered.rgba[3] == 0,
            "missing filter or transparency in export");
    for (auto format : {still::Format::Png, still::Format::Jpeg, still::Format::Tiff, still::Format::Tga,
                        still::Format::Bmp, still::Format::WebP, still::Format::Pic, still::Format::Sgi}) {
        opts.format = format;
        auto file = dir / ("Still" + std::string(still::suffix(format)));
        still::write(file, source, opts);
        auto bytes = read_file(file);
        require(!bytes.empty(), "empty image file");
        if (format == still::Format::Tiff || format == still::Format::Tga) {
            auto decoded = format == still::Format::Tiff ? decode_tiff(bytes) : decode_tga(bytes);
            require(decoded.width == 513 && decoded.height == 513 && !decoded.pixel(0, 0).a &&
                        decoded.pixel(5, 7) == Pixel::rgba8(230, 179, 156) &&
                        decoded.pixel(497, 501) == Pixel::rgba8(0, 0, 255),
                    "compressed strips or RLE did not preserve final pixels");
        }
        if (format == still::Format::Sgi || format == still::Format::Pic) {
            auto image = format == still::Format::Sgi ? decode_sgi(bytes) : decode_pic(bytes);
            require(image.pixel(5, 7) == Pixel::rgba8(230, 179, 156), "legacy RGB packet");
        }
        if (format == still::Format::Png) {
            refused([&] { still::write(file, source, opts); }, "replaced existing output");
            require(read_file(file) == bytes, "failed output modified existing file");
        }
    }
    opts = {};
    opts.area = still::Region::Content;
    opts.crop = {1, 2, 2, 3};
    opts.scale = 50;
    opts.dpi = 300;
    auto tight = still::process(source, opts);
    require(tight.width == 245 && tight.height == 245 && tight.dpi == 300,
            "bounding content, edge trims or output size");
    opts.width = 7;
    opts.height = 0;
    require(still::process(source, opts).height == 7, "aspect preserving pixel size");
    opts.area = still::Region::Selection;
    refused([&] { still::process(source, opts); }, "empty selection exported");
    opts = {};
    opts.crop[0] = 513;
    refused([&] { still::process(source, opts); }, "zero size accepted");
    auto expected = Pixel::rgba8(230, 179, 156);
    for (bool dga : {true, false}) {
        auto data = interchange::drawing(source, dga);
        write_file_atomic(dir / (dga ? "art.dga" : "art.psd"), data);
        bool simplified = false;
        auto decoded = dga ? decode_cel(data) : media::psd_drawing(data, source.code, simplified);
        require(decoded.layers.size() == 1 && decoded.layers[0].appearance.effects.nodes.empty() &&
                    decoded.layers[0].planes[0].raster->pixel(5, 7) == expected,
                "delivery must bake exactly once");
    }
    auto plain = doc;
    plain.layers[0].appearance.effects = {};
    auto base_psd = media::export_psd(plain, source.code);
    auto attached = media::write_psd(doc, base_psd, source.code);
    require(decode_psd(attached).pixel(5, 7) == Pixel::rgba8(25, 76, 99), "working PSD baked adjustment into RGB");
    bool simplified = false;
    auto reopened = media::psd_drawing(attached, source.code, simplified);
    require(!simplified && reopened.layers[0].appearance.effects == doc.layers[0].appearance.effects &&
                reopened.layers[0].planes[0].raster->pixel(5, 7) == Pixel::rgba8(25, 76, 99),
            "PSD adjustment attachment missing");
    auto next = media::write_psd(reopened, attached, source.code);
    auto second = media::psd_drawing(next, source.code, simplified);
    require(second.layers[0].appearance.effects == doc.layers[0].appearance.effects &&
                next.size() < attached.size() + 64,
            "PSD repeated save duplicated the graph");
    second.layers[0].appearance.effects = {};
    auto removed = media::write_psd(second, next, source.code);
    require(media::psd_drawing(removed, source.code, simplified).layers[0].appearance.effects.nodes.empty(),
            "PSD still contains cleared filter");
    require(doc.layers[0].appearance.effects.nodes.size() == 1 && raster.pixel(5, 7) == Pixel::rgba8(25, 76, 99),
            "export changed editable source");
}
void toonz(const fs::path& dir) {
    CutSpec c;
    c.width = 97;
    c.height = 64;
    c.vector = false;
    c.frames = 7;
    c.drawings = 2;
    c.hold = 3;
    auto p = Project::create_cut(c);
    for (auto index : {0u, 1u}) {
        auto id = p.resolve(c.bank, 0, index * 3);
        require(bool(id), "missing sample exposure");
        auto& plane = *p.drawing(*id).document->data.active_plane()->raster;
        for (int y = 9; y < 42; ++y)
            for (int x = 11; x < 70; ++x)
                plane.set_pixel(x, y, index ? Pixel::rgba8(0, 0, 255) : Pixel::rgba8(255, 0, 0));
    }
    auto& sheet = p.sheet()->data();
    auto table = interchange::csv(sheet, c.bank, p.encoding());
    require(table.size() > 20 && table[0] == 239 && table[1] == 187 && table[2] == 191, "CSV encoding");
    auto plan = interchange::Scene::capture(p, c.bank);
    require(plan.levels.size() == 1 && plan.levels[0].pictures.size() == 2 && plan.levels[0].cells[0].row == 0 &&
                plan.levels[0].cells[0].count == 3,
            "Opentoonz sheet lost hold");
    auto root = dir / "Demo";
    plan.write(root);
    auto manifest = read_file(root / "scenes.xml");
    auto settings = read_file(root / "Demo_otprj.xml");
    require(std::string(manifest.begin(), manifest.end()).find("projectFolder") != std::string::npos &&
                std::string(settings.begin(), settings.end()).find("path=\"drawings\"") != std::string::npos,
            "standalone OpenToonz compositor cannot resolve the scene's project");
    auto bytes = read_file(root / "Demo.tnz");
    auto scene = std::string(bytes.begin(), bytes.end());
    require(scene.find("<cell>0 3 <level id=\"1\"/> 0001 0</cell>") != scene.npos &&
                scene.find("$scenefolder/drawings/L0001..png") != scene.npos &&
                fs::is_regular_file(root / "drawings" / "L0001.0002.png"),
            "unbound column or missing cell");
    refused([&] { plan.write(root); }, "overwrote existing scene");
}
void zipped(const fs::path& dir) {
    CutSpec c;
    c.width = 83;
    c.height = 47;
    c.vector = false;
    c.drawings = 2;
    c.frames = 12;
    auto p = Project::create_cut(c);
    p.active().document->data.active_plane()->raster->set_pixel(10, 7, Pixel::rgba8(10, 57, 89));
    finish::Options opts;
    opts.zip = true;
    opts.skip_empty = false;
    opts.format = finish::Format::Png;
    finish::Progress progress;
    auto path = dir / "Sequence.zip";
    auto out = finish::Plan::capture(p, opts).write(path, progress);
    require(out.pictures == 2 && fs::is_regular_file(path), "ZIP sequence");
    auto saved = StarPackage::open(path, {}, {65001});
    int count = 0;
    for (auto& e : fs::recursive_directory_iterator(saved->root()))
        if (e.path().extension() == ".png")
            ++count;
    require(count == 2, "lost frames in ZIP");
}
}  // namespace
int main(int argc, char** argv) try {
    Temporary temp;
    const auto dir = argc == 2 ? fs::path(argv[1]) : temp.path;
    fs::create_directories(dir);
    sampling();
    jpeg_profile();
    packed_rows();
    animations(dir);
    zipped(dir);
    pictures(dir);
    toonz(dir);
    std::cout << "Animated files, resampling and ZIP sequence OK\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
