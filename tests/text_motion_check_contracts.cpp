#include "command_support.hpp"
#include "retas/motion_check.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/preview.hpp"
#include "retas/png.hpp"
#include "retas/adjust_plane.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include "retas/batch_image_codec.hpp"
#include <iostream>
#include <limits>
#include <thread>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, why);
}
DocumentData fixture(double child = 288, int density = 50) {
    auto data = make_document(96, 64, 32, 144);
    Layer owner;
    owner.family = 0x40000800;
    owner.common.width = 96;
    owner.common.height = 64;
    owner.common.resolution = 72;
    owner.common.opacity = density;
    owner.common.x = 36;
    owner.common.y = 16;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = child;
    TextParameters t;
    t.text = ascii("Hg");
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {2, 3};
    t.line_anchor = {20, 30};
    t.line_enabled = 1;
    t.text_color = 0xff;
    t.line_color = 0xff0000;
    p.specific = encode_text_parameters(t);
    owner.planes = {p};
    data.layers = {owner};
    return data;
}
Plane& plane(DocumentData& data) {
    return data.layers[0].planes[0];
}
MotionFrameRequest request() {
    MotionFrameRequest r;
    r.fixed_area = {0, 0, 96, 64};
    r.text_fonts = MotionTextFonts::Platform;
    return r;
}
struct Byte {
    unsigned r{255}, g{255}, b{255}, a{};
};
Byte behind(Byte d, Byte s) {
    if (!s.a || d.a == 255)
        return d;
    if (s.a == 255 && !d.a)
        return s;
    const unsigned weight = s.a * (255 - d.a) / 255;
    const auto c = [&](unsigned old, unsigned incoming) {
        return unsigned(std::max(0, int(old) - int((255 - incoming) * weight / 255)));
    };
    return {c(d.r, s.r), c(d.g, s.g), c(d.b, s.b), 255 - (255 - s.a) * (255 - d.a) / 255};
}
Pixel finish(Byte d, std::uint32_t bg) {
    if (!d.a)
        return Pixel::rgba8(bg & 255, (bg >> 8) & 255, (bg >> 16) & 255);
    const auto c = [&](unsigned value, unsigned background) {
        return unsigned(std::max(0, int(value) - int((256 - d.a) * (255 - background) >> 8)));
    };
    return Pixel::rgba8(c(d.r, bg & 255), c(d.g, (bg >> 8) & 255), c(d.b, (bg >> 16) & 255));
}
bool ink(const text_font_detail::Mask& mask, int x, int y, int ox, int oy) {
    const auto a = std::int64_t(x) - ox - mask.origin[0], b = std::int64_t(y) - oy - mask.origin[1];
    return a >= 0 && b >= 0 && a < mask.raster.width && b < mask.raster.height && mask.raster.pixel(int(a), int(b)).a;
}
Raster oracle(DocumentData data, TextFontBackend& fonts, const MotionFrameRequest& r) {
    fonts.prepare_image(data);
    Raster out(96, 64, 32, 144);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 96; ++x) {
            Byte p;
            for (std::size_t i = data.layers.size(); i-- > 0;) {
                const auto& l = data.layers[i];
                if (!l.common.flags[1])
                    continue;
                for (std::size_t k = l.planes.size(); k-- > 0;) {
                    const auto& q = l.planes[k];
                    if (!q.common.flags[1])
                        continue;
                    const auto& cache = *q.runtime_text_cache;
                    const auto& m = *cache.masks;
                    const auto alpha = l.common.opacity == 1    ? 3
                                       : l.common.opacity == 50 ? 127
                                                                : unsigned(l.common.opacity * 255 / 100);
                    const int ox = cache.image_geometry ? 0 : l.common.x, oy = cache.image_geometry ? 0 : l.common.y;
                    const auto paint = [&](const text_font_detail::Mask& a, std::uint32_t color) {
                        if (ink(a, x, y, ox, oy))
                            p = behind(p, {color & 255, (color >> 8) & 255, (color >> 16) & 255, alpha});
                    };
                    paint(m.glyph, m.text_color);
                    if (m.leader)
                        paint(*m.leader, m.line_color);
                }
            }
            if (r.settings.show_light_table && r.light_table) {
                const auto c = r.light_table->pixel(x, y);
                p = behind(p, {unsigned(c.r >> 8), unsigned(c.g >> 8), unsigned(c.b >> 8), unsigned(c.a >> 8)});
            }
            out.set_pixel(x, y, finish(p, r.settings.background));
        }
    return out;
}
void lazy_fonts() {

    auto d = fixture();
    auto r = request();
    plane(d).specific = {0xff};
    d.layers[0].common.flags[1] = 0;
    check(prepare_motion_check_frame(d, r).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "hidden owner skips malformed Text without platform initialization");
    d.layers[0].common.flags[1] = 1;
    plane(d).common.flags[1] = 0;
    check(prepare_motion_check_frame(d, r).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "hidden child skips malformed Text without platform initialization");
    plane(d).common.flags[1] = 1;
    r.only_line = true;
    check(prepare_motion_check_frame(d, r).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "OnlyLine excludes Text before decoding or font initialization");
    r.only_line = false;
    d = fixture();
    auto t = decode_text_parameters(plane(d).specific);
    t.text = {0, 'X'};
    t.font_size = INT32_MAX;
    plane(d).specific = encode_text_parameters(t);
    r.text_fonts = MotionTextFonts::None;
    check(prepare_motion_check_frame(d, r).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "empty runtime string suppresses leader and invalid font before provider access");
    d = fixture();
    r = request();
    check(prepare_motion_check_frame(d, r).width == 96, "active Text renders without an application object");
    r.fixed_area = {200, 200, 16, 16};
    check(prepare_motion_check_frame(d, r).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "empty frame intersection follows existing BG policy without fonts");
}
void pixels(TextFontBackend& fonts) {
    for (auto family : {0x40000800u, 0x48040800u})
        for (double dpi : {72.0, 144.0, 288.0})
            for (int density : {0, 1, 50, 100}) {
                auto d = fixture(dpi, density);
                d.layers[0].family = family;
                auto r = request();
                r.settings.background = 0x734521;
                const auto before = plane(d).specific;
                const auto output = prepare_motion_check_frame(d, r), expected = oracle(d, fonts, r);
                check(
                    output.same_pixels(expected),
                    "Motion positive image geometry and literal BYTE/BG arithmetic agree at both owner families, mixed DPI and four densities");
                check(!plane(d).runtime_text_cache && plane(d).specific == before,
                      "private preparation leaves source payload and cache untouched");
                if (density == 50) {
                    auto lt = std::make_shared<Raster>(96, 64, 32, 144);
                    for (int y = 0; y < 64; ++y)
                        for (int x = 0; x < 96; ++x)
                            lt->set_pixel(x, y, Pixel::rgba8(30, 100, 210, 91));
                    r.light_table = lt;
                    r.settings.show_light_table = 1;
                    check(prepare_motion_check_frame(d, r).same_pixels(oracle(d, fonts, r)),
                          "Text raw complement precedes LightTable multiplication and explicit colored BG");
                }
            }
    auto d = fixture();
    auto r = request();
    const auto one = prepare_motion_check_frame(d, r);
    auto hidden = plane(d);
    hidden.common.flags[1] = 0;
    hidden.specific = {0xff};
    d.layers[0].planes.push_back(hidden);
    check(prepare_motion_check_frame(d, r).same_pixels(one),
          "hidden second child cannot enable StandardImage root normalization");
    d = fixture();
    d.layers[0].planes.push_back(plane(d));
    auto t = decode_text_parameters(d.layers[0].planes[1].specific);
    t.text_color = 0x00ff00;
    t.line_color = 0xff;
    d.layers[0].planes[1].specific = encode_text_parameters(t);
    auto second = d.layers[0];
    second.common.x += 7;
    second.common.y -= 4;
    d.layers.push_back(second);
    check(prepare_motion_check_frame(d, r).same_pixels(oracle(d, fonts, r)),
          "multiple owners and children retain reverse order with glyph before leader");
    d = fixture();
    fonts.prepare_image(d);
    const auto cached = plane(d).runtime_text_cache;
    auto corrupt = std::make_shared<TextRasterCache>(*cached);
    corrupt->masks.reset();
    corrupt->raster.tiles[{0, 0}] = {};
    plane(d).runtime_text_cache = corrupt;
    check(prepare_motion_check_frame(d, r).same_pixels(one) && plane(d).runtime_text_cache == corrupt,
          "Motion rebuilds raw Text and neither trusts nor replaces external display caches");
    r.text_fonts = MotionTextFonts::None;
    rejects([&] { prepare_motion_check_frame(d, r); },
            "a prepared display cache cannot bypass the explicit Motion font provider");
    for (int mode : {2, 4}) {
        d = fixture();
        d.layers[0].common.opacity_mode = mode;
        auto lower = make_document(96, 64, 32, 144).layers[0];
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 96; ++x)
                lower.planes[0].raster->set_pixel(x, y, Pixel::rgba8(0, 255, 0));
        d.layers.insert(d.layers.begin(), lower);
        r = request();
        check(prepare_motion_check_frame(d, r).pixel(95, 63) == Pixel::rgba8(0, 255, 0),
              "Motion owner mode2/4 does not stop lower stack");
    }
    d = fixture();
    auto edited = d;
    plane(edited).common.opacity = 0;
    plane(edited).common.opacity_mode = 5;
    plane(edited).common.flags[4] = 1;
    plane(edited).common.color = 0;
    edited.layers[0].common.opacity_mode = 4;
    check(prepare_motion_check_frame(edited, r).same_pixels(one),
          "Motion Text ignores child density/mode/fixed color and owner mode");
    Layer adjust;
    adjust.family = 0x40000200;
    adjust.common.width = 96;
    adjust.common.height = 64;
    adjust.specific = {0, 0, 0, 0};
    Plane helper;
    helper.family = 0x40000010;
    AdjustParameters params;
    params.settings = ContrastSettings{0, 50};
    helper.specific = encode_adjust_parameters(params);
    adjust.planes = {helper};
    edited.layers.push_back(adjust);
    check(prepare_motion_check_frame(edited, r).same_pixels(one), "Motion Text bypasses active Adjust RGB tables");
    bool differs{};
    fonts.prepare_image(d);
    const auto view = PreviewScene(d).render_layers({0, 0, 96, 64});
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 96; ++x)
            differs |=
                one.pixel(x, y) !=
                finish({view.pixel(x, y).r, view.pixel(x, y).g, view.pixel(x, y).b, view.pixel(x, y).a}, 0xffffff);
    check(differs, "Motion positive placement cannot silently use ordinary zero-placement view");
    d = fixture();
    d.layers[0].common.x = -5;
    d.layers[0].common.y = -3;
    r = request();
    const auto full = oracle(d, fonts, r);
    r.fixed_area = {7, 5, 41, 31};
    const auto crop = prepare_motion_check_frame(d, r);
    for (int y = 0; y < 31; ++y)
        for (int x = 0; x < 41; ++x)
            check(crop.pixel(x, y) == full.pixel(x + 7, y + 5), "negative origin and subregion retain source offsets");
    d = fixture();
    r = request();
    const auto normal = prepare_motion_check_frame(d, r);
    r.settings.scale = 50;
    const auto small = prepare_motion_check_frame(d, r);
    check(small.width == 48 && small.height == 32, "Scale50 shrinks bitmap after target-DPI font generation");
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 48; ++x) {
            unsigned a{}, b{}, c{};
            for (int yy = 0; yy < 2; ++yy)
                for (int xx = 0; xx < 2; ++xx) {
                    auto p = normal.pixel(2 * x + xx, 2 * y + yy);
                    a += p.r >> 8;
                    b += p.g >> 8;
                    c += p.b >> 8;
                }
            check(small.pixel(x, y) == Pixel::rgba8(a / 4, b / 4, c / 4),
                  "post-font reduction preserves native bin arithmetic");
        }
}
void limits() {
    auto d = fixture();
    auto r = request();
    std::stop_source stopped;
    stopped.request_stop();
    rejects([&] { prepare_motion_check_frame(d, r, stopped.get_token()); }, "cancelled preparation publishes nothing");
    auto huge = d;
    auto p = decode_text_parameters(plane(huge).specific);
    p.font_size = 4097;
    plane(huge).specific = encode_text_parameters(p);
    rejects([&] { prepare_motion_check_frame(huge, r); }, "bounded point size enforced through Motion producer");
    huge.layers[0].common.opacity = 0;
    huge.layers[0].common.x = 10000;
    rejects([&] { prepare_motion_check_frame(huge, r); }, "density0 and off-page nonempty Text still validate fonts");
    r.text_fonts = MotionTextFonts(99);
    rejects([&] { prepare_motion_check_frame(d, r); }, "invalid provider rejects explicitly");
    PreviewOptions o;
    o.motion_check = true;
    o.motion_platform_text_fonts = true;
    std::array<std::uint64_t, 2> charge{};
    PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1}, charge);
    const auto seed = std::array<std::uint64_t, 2>{std::uint64_t(PTRDIFF_MAX) - charge[0] - 1, 0};
    o.resources = seed;
    PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1});
    auto two = d;
    two.layers[0].planes.push_back(plane(d));
    rejects([&] { PreviewScene scene(two, nullptr, {}, o); },
            "two Text sources share retained storage admission before allocation");
    o.resources = {0, UINT64_MAX - charge[1] - 1};
    PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1});
    rejects([&] { PreviewScene scene(two, nullptr, {}, o); },
            "two Text sources share retained work admission before font generation");
    o.resources = {};
    o.motion_stop = stopped.get_token();
    rejects([&] { PreviewScene scene(d, nullptr, {}, o); }, "Scene passes Motion cancellation into mask preparation");
    bool equal{};
    const auto foreground = prepare_motion_check_frame(d, request());
    std::thread thread([&] {
        try {
            equal = prepare_motion_check_frame(d, request()).same_pixels(foreground);
        } catch (...) {
        }
    });
    thread.join();
    check(equal, "worker and foreground motion frames agree");
}
void session(TextFontBackend& fonts) {
    auto a = fixture(), b = fixture(72);
    fonts.prepare_image(a);
    auto alias = a.layers[0].planes[0].runtime_text_cache;
    auto expected_a = prepare_motion_check_frame(a, request()), expected_b = prepare_motion_check_frame(b, request());
    int loads{};
    CelSequenceProviders p;
    p.load = [&](const auto&, std::stop_token) -> std::optional<BatchDecodedImage> {
        ++loads;
        return BatchDecodedImage{b, {}};
    };
    CelSequence seq({"A.cel", "B.cel"}, 1, {b, {}}, p);
    seq.document().data = a;
    auto nested = std::make_shared<DocumentData>(a);
    a.original_content = nested;
    const auto snapshot = modal_detail::frozen(a, {}, false);
    check(!snapshot.layers[0].planes[0].runtime_text_cache &&
              !snapshot.original_content->layers[0].planes[0].runtime_text_cache,
          "Motion freeze drops root and nested derived Text cache references");
    MotionCheckSession player(seq, request());
    seq.document().data.layers[0].planes[0].specific = {0xff};
    for (const auto& [key, bytes] : alias->masks->glyph.raster.tiles) {
        (void)key;
        std::fill(bytes->begin(), bytes->end(), 0);
    }
    check(loads == 0 && player.cached_frames() == 0, "session snapshot does not eagerly load or prepare frames");
    const auto first = player.tick(0);
    check(loads == 1 && first.frame->same_pixels(expected_b),
          "noncurrent frame loads lazily and uses positive-DPI Text masks");
    const auto live = player.tick(41);
    check(live.frame->same_pixels(expected_a),
          "unsaved live raw Text remains frozen across payload and external mask-alias mutation");
    check(player.tick(82).frame == first.frame && loads == 1 && player.cached_frames() == 2,
          "prepared Motion frames are immutable and reused across wrap");
    const auto prefs = player.close();
    check(!prefs.empty() && seq.index() == 1 && plane(seq.document().data).specific == Bytes{0xff},
          "normal close persists settings without navigating or changing live Text");
    CelSequence broken({"A.cel", "B.cel"}, 0, {fixture(), {}}, {});
    auto fail = request();
    fail.text_fonts = MotionTextFonts::None;
    MotionCheckSession rejected(broken, fail);
    rejects([&] { rejected.tick(0); }, "font failure invalidates session before frame publication");
    rejects([&] { rejected.close(); }, "failed font session cannot persist preferences");
}
std::filesystem::path path(const std::string& p) {
#ifdef _WIN32
    return test_cli::path(p);
#else
    return std::filesystem::path(p);
#endif
}
int run(const std::string& exe, const test_cli::Arguments& args) {
    const auto p = test_cli::invoke(exe, args);
    if (p.code == 0)
        check(p.error.empty(), "successful Motion CLI has no diagnostics");
    return p.code;
}
void cli(const std::string& exe) {
    test_cli::TemporaryDirectory dir;
    const auto a = dir.path() + "/A.cel", b = dir.path() + "/B.cel", out = dir.path() + "/out.png",
               prefs = dir.path() + "/motion.pff";
    auto first = fixture(), second = fixture(72);
    write_file_atomic(path(a), encode_cel(first));
    write_file_atomic(path(b), encode_cel(second));
    const auto a_wire = read_file(path(a)), b_wire = read_file(path(b));
    write_file_atomic(path(prefs),
                      encode_preference_archive(PrefArchive{{ascii("BGColor"), pref_i32_payload(0x734521)}}));
    const auto pref_wire = read_file(path(prefs));
    const Bytes sentinel{1, 2, 3};
    write_file_atomic(path(out), sentinel);
    const test_cli::Arguments args{a, out,       "motion-check", "--frame", a,  "--frame",
                                   b, "--prefs", prefs,          "--steps", "2"};
    check(run(exe, args) != 0 && read_file(path(out)) == sentinel && read_file(path(prefs)) == pref_wire,
          "default provider rejects Text without publishing PNG or preferences");
    auto enabled = args;
    enabled << "--text-font-backend" << "system";
    check(run(exe, enabled) == 0, "explicit platform Motion CLI builds live and loaded Text frames");
    auto r = request();
    r.settings.background = 0x734521;
    const auto expected = prepare_motion_check_frame(second, r);
    auto bytes = read_file(path(out));
    const auto codecs = default_batch_image_codecs();
    if (const auto* decoder = codecs.find("png"); decoder && decoder->decode) {
        auto image = decoder->decode("png", bytes, {}).data;
        const auto& png = *image.layers.at(0).planes.at(0).raster;
        check(png.width == 96 && png.height == 64, "real Motion CLI writes a decoded PNG");
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 96; ++x)
                check(png.pixel(x, y) == expected.pixel(x, y), "Motion CLI PNG preserves Text and colored background");
    } else
        check(bytes == encode_png(expected), "Motion CLI writes the second frame, including Text");
    auto duplicate = enabled;
    duplicate << "--text-font-backend" << "system";
    check(run(exe, duplicate) != 0, "repeated provider rejects before processing frames");
    enabled = args;
    enabled << "--text-font-backend" << "bogus";
    const auto previous = read_file(path(out));
    check(run(exe, enabled) != 0 && read_file(path(out)) == previous,
          "invalid explicit provider fails before output replacement");
    check(read_file(path(a)) == a_wire && read_file(path(b)) == b_wire, "Motion CLI never changes source CEL files");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc != 2)
            throw std::runtime_error("CLI argument required");
        lazy_fonts();
        TextFontBackend fonts;
        pixels(fonts);
        limits();
        session(fonts);
        cli(test_cli::executable(argv[1]));
        std::cout << checks << " Text MotionCheck CPU/CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "After " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
