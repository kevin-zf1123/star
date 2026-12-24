#include "display.hpp"
#include "display_source.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <ColorSync/ColorSync.h>
#elif defined(RETAS_USE_LCMS)
#include <lcms2.h>
#endif

namespace retas::studio {
namespace ui = spiderui;
namespace {
#ifdef __APPLE__
struct Release {
    void operator()(CFTypeRef p) const {
        if (p)
            CFRelease(p);
    }
};
template <class T> using Handle = std::unique_ptr<std::remove_pointer_t<T>, Release>;
using Profile = Handle<ColorSyncProfileRef>;
using Transform = Handle<ColorSyncTransformRef>;
Profile profile(std::span<const std::uint8_t> bytes) {
    if (bytes.empty())
        return Profile(ColorSyncProfileCreateWithName(kColorSyncSRGBProfile));
    auto data = Handle<CFDataRef>(CFDataCreate(nullptr, bytes.data(), CFIndex(bytes.size())));
    if (!data)
        throw std::bad_alloc();
    Profile p(ColorSyncProfileCreate(data.get(), nullptr));
    if (!p || !ColorSyncProfileVerify(p.get(), nullptr, nullptr))
        throw std::invalid_argument("Invalid ICC profile");
    return p;
}
CFStringRef intent(RenderingIntent i) {
    switch (i) {
    case RenderingIntent::Relative:
        return kColorSyncRenderingIntentRelative;
    case RenderingIntent::Perceptual:
        return kColorSyncRenderingIntentPerceptual;
    case RenderingIntent::Saturation:
        return kColorSyncRenderingIntentSaturation;
    case RenderingIntent::Absolute:
        return kColorSyncRenderingIntentAbsolute;
    }
    throw std::invalid_argument("Invalid rendering intent");
}
Transform make_transform(const Profile& source, const Profile& destination, RenderingIntent mode, bool bpc,
                         const Profile* proof = nullptr) {
    auto sequence = Handle<CFMutableArrayRef>(CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks));
    if (!sequence)
        throw std::bad_alloc();
    auto add = [&](const Profile& profile, CFStringRef direction, CFStringRef rendering) {
        if (!profile)
            throw std::invalid_argument("Missing ColorSync profile");
        const void* keys[] = {kColorSyncProfile, kColorSyncTransformTag, kColorSyncRenderingIntent,
                              kColorSyncBlackPointCompensation};
        const void* values[] = {profile.get(), direction, rendering, bpc ? kCFBooleanTrue : kCFBooleanFalse};
        auto step = Handle<CFDictionaryRef>(CFDictionaryCreate(nullptr, keys, values, 4, &kCFTypeDictionaryKeyCallBacks,
                                                               &kCFTypeDictionaryValueCallBacks));
        if (!step)
            throw std::bad_alloc();
        CFArrayAppendValue(sequence.get(), step.get());
    };
    add(source, kColorSyncTransformDeviceToPCS, intent(mode));
    if (proof) {
        add(*proof, kColorSyncTransformPCSToDevice, intent(mode));
        add(*proof, kColorSyncTransformDeviceToPCS, intent(RenderingIntent::Relative));
    }
    add(destination, kColorSyncTransformPCSToDevice, proof ? intent(RenderingIntent::Relative) : intent(mode));
    Transform t(ColorSyncTransformCreate(sequence.get(), nullptr));
    if (!t)
        throw std::invalid_argument("Could not build a ColorSync transform");
    return t;
}
void convert_pixels(const Transform& t, const std::uint8_t* src, std::uint8_t* dst, std::size_t width, std::size_t h,
                    ColorSyncAlphaInfo source = kColorSyncAlphaLast,
                    ColorSyncAlphaInfo destination = kColorSyncAlphaLast) {
    if (!ColorSyncTransformConvert(t.get(), width, h, dst, kColorSync8BitInteger, destination, width * 4, src,
                                   kColorSync8BitInteger, source, width * 4, nullptr))
        throw std::runtime_error("ColorSync pixel conversion failed");
}
#elif defined(RETAS_USE_LCMS)
struct FreeProfile {
    void operator()(cmsHPROFILE p) const { cmsCloseProfile(p); }
};
struct FreeTransform {
    void operator()(cmsHTRANSFORM p) const { cmsDeleteTransform(p); }
};
using Profile = std::unique_ptr<void, FreeProfile>;
using Transform = std::unique_ptr<void, FreeTransform>;
Profile profile(std::span<const std::uint8_t> bytes) {
    if (bytes.size() > UINT32_MAX)
        throw std::invalid_argument("ICC profile too large");
    Profile p(bytes.empty() ? cmsCreate_sRGBProfile()
                            : cmsOpenProfileFromMem(bytes.data(), cmsUInt32Number(bytes.size())));
    if (!p)
        throw std::invalid_argument("Invalid ICC profile");
    return p;
}
void convert_pixels(const Transform& t, const std::uint8_t* src, std::uint8_t* dst, std::size_t width, std::size_t h) {
    if (width > UINT32_MAX)
        throw std::invalid_argument("Image too wide");
    for (std::size_t y = 0; y < h; ++y)
        cmsDoTransform(t.get(), src + y * width * 4, dst + y * width * 4, cmsUInt32Number(width));
}
#endif
std::uint8_t byte(double v) {
    return std::uint8_t(std::clamp(std::round(v * 255.), 0., 255.));
}
}  // namespace
ICC stock_profile(StockProfile kind) {
#ifdef __APPLE__
    CFStringRef names[] = {kColorSyncSRGBProfile,    kColorSyncDisplayP3Profile, kColorSyncAdobeRGB1998Profile,
                           kColorSyncITUR709Profile, kColorSyncITUR2020Profile,  kColorSyncGenericCMYKProfile};
    if (std::size_t(kind) >= std::size(names))
        throw std::invalid_argument("Unknown profile");
    Profile p(ColorSyncProfileCreateWithName(names[unsigned(kind)]));
    if (!p)
        throw std::runtime_error("ColorSync profile not installed");
    auto data = Handle<CFDataRef>(ColorSyncProfileCopyData(p.get(), nullptr));
    if (!data)
        throw std::runtime_error("Cannot export ColorSync profile");
    return {CFDataGetBytePtr(data.get()), CFDataGetBytePtr(data.get()) + CFDataGetLength(data.get())};
#elif defined(RETAS_USE_LCMS)
    if (kind == StockProfile::GenericCMYK)
        throw std::runtime_error("Select a local CMYK profile");
    // Use output-referred SDR curves for the two video spaces. All
    // primaries are D65. Little CMS adapts their colorants to the ICC PCS.
    auto build = [](StockProfile choice) {
        Profile result;
        if (choice == StockProfile::SRGB)
            result.reset(cmsCreate_sRGBProfile());
        else {
            const cmsCIExyY white{.3127, .3290, 1};
            cmsCIExyYTRIPLE primaries{};
            const char* name{};
            using Curve = std::unique_ptr<cmsToneCurve, decltype(&cmsFreeToneCurve)>;
            Curve curve(nullptr, cmsFreeToneCurve);
            switch (choice) {
            case StockProfile::DisplayP3: {
                name = "Display P3";
                primaries = {{.680, .320, 1}, {.265, .690, 1}, {.150, .060, 1}};
                constexpr cmsFloat64Number srgb[]{2.4, 1 / 1.055, .055 / 1.055, 1 / 12.92, .04045};
                curve.reset(cmsBuildParametricToneCurve(nullptr, 4, srgb));
                break;
            }
            case StockProfile::AdobeRGB:
                name = "Adobe RGB (1998)";
                primaries = {{.640, .330, 1}, {.210, .710, 1}, {.150, .060, 1}};
                curve.reset(cmsBuildGamma(nullptr, 563. / 256.));
                break;
            case StockProfile::Rec709:
                name = "Rec. 709 SDR";
                primaries = {{.640, .330, 1}, {.300, .600, 1}, {.150, .060, 1}};
                curve.reset(cmsBuildGamma(nullptr, 2.4));
                break;
            case StockProfile::Rec2020:
                name = "Rec. 2020 SDR";
                primaries = {{.708, .292, 1}, {.170, .797, 1}, {.131, .046, 1}};
                curve.reset(cmsBuildGamma(nullptr, 2.4));
                break;
            default:
                throw std::invalid_argument("Unknown profile");
            }
            if (!curve)
                throw std::runtime_error("Cannot create RGB transfer curve");
            cmsToneCurve* curves[]{curve.get(), curve.get(), curve.get()};
            result.reset(cmsCreateRGBProfile(&white, &primaries, curves));
            std::unique_ptr<cmsMLU, decltype(&cmsMLUfree)> label(cmsMLUalloc(nullptr, 1), cmsMLUfree);
            if (!result || !label || !cmsMLUsetASCII(label.get(), "en", "US", name) ||
                !cmsWriteTag(result.get(), cmsSigProfileDescriptionTag, label.get()))
                throw std::runtime_error("Cannot create named RGB profile");
        }
        cmsUInt32Number length = 0;
        if (!result || !cmsSaveProfileToMem(result.get(), nullptr, &length) || !length)
            throw std::runtime_error("Cannot size RGB profile");
        ICC bytes(length);
        if (!cmsSaveProfileToMem(result.get(), bytes.data(), &length) || bytes.size() != length ||
            inspect_icc(bytes) != ProfileSpace::RGB)
            throw std::runtime_error("Cannot encode RGB profile");
        return bytes;
    };
    // Keep the same serialized profile for UI comparisons and export jobs.
    static const std::array profiles{build(StockProfile::SRGB), build(StockProfile::DisplayP3),
                                     build(StockProfile::AdobeRGB), build(StockProfile::Rec709),
                                     build(StockProfile::Rec2020)};
    return profiles.at(std::size_t(kind));
#else
    if (kind != StockProfile::SRGB)
        throw std::runtime_error("Select a local ICC file");
    return {};
#endif
}
std::string icc_name(std::span<const std::uint8_t> data) {
    if (data.empty())
        return "sRGB";
#ifdef __APPLE__
    auto p = profile(data);
    Handle<CFStringRef> label(ColorSyncProfileCopyDescriptionString(p.get()));
    if (!label)
        return "ICC";
    auto capacity = CFStringGetMaximumSizeForEncoding(CFStringGetLength(label.get()), kCFStringEncodingUTF8) + 1;
    if (capacity <= 0)
        return "ICC";
    std::string text(std::size_t(capacity), 0);
    if (!CFStringGetCString(label.get(), text.data(), capacity, kCFStringEncodingUTF8))
        return "ICC";
    text.resize(std::char_traits<char>::length(text.c_str()));
    return text;
#elif defined(RETAS_USE_LCMS)
    auto p = profile(data);
    auto size = cmsGetProfileInfoASCII(p.get(), cmsInfoDescription, "en", "US", nullptr, 0);
    if (!size)
        return "ICC";
    std::string result(size, 0);
    cmsGetProfileInfoASCII(p.get(), cmsInfoDescription, "en", "US", result.data(), size);
    if (result.back() == 0)
        result.pop_back();
    return result;
#else
    return "ICC";
#endif
}
struct DisplayColors::Impl {
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    Transform art, interface, ink_out, ink_in;
    ui::Picture cube;
    const ui::Picture& playback_cube() {
        if (cube)
            return cube;
        // 86 samples per channel place every vertex on an exact 8-bit
        // value, including both endpoints. The renderer interpolates the
        // three channels, preserving alpha from the original texture.
        constexpr unsigned step = 3, side = 1 + 255 / step;
        constexpr unsigned w = 8 * side, h = ((side + 7) / 8) * side;
        auto dest = std::make_shared<ui::Image>(w, h);
        std::vector<std::uint8_t> src(dest->rgba.size());
        for (unsigned b = 0; b < side; ++b)
            for (unsigned g = 0; g < side; ++g) {
                auto at = src.data() + 4 * ((b / 8 * side + g) * w + b % 8 * side);
                for (unsigned r = 0; r < side; ++r) {
                    *at++ = std::uint8_t(r * step);
                    *at++ = std::uint8_t(g * step);
                    *at++ = std::uint8_t(b * step);
                    *at++ = 255;
                }
            }
        convert_pixels(art, src.data(), dest->rgba.data(), w, h);
        cube = std::move(dest);
        return cube;
    }
#endif
#ifdef __APPLE__
    Transform lab_out, lab_in;
#endif
    std::map<std::pair<bool, unsigned>, ui::Color> wells;
    std::map<std::weak_ptr<const ui::Image>, Conversion, std::owner_less<>> gallery;
};
void DisplayColors::reset(const ColorProfile& config, std::span<const std::uint8_t> monitor) {
    validate_profile(config);
    auto p = std::make_shared<Impl>();
#ifdef __APPLE__
    auto src = profile(config.working), dst = profile(monitor);
    Profile proof;
    if (!config.proof.empty())
        proof = profile(config.proof);
    const auto mode = config.intent;
    const auto bpc = config.compensate_black;
    if (!config.working.empty() || config.preview || !monitor.empty())
        p->art = make_transform(src, dst, mode, bpc, config.preview ? &proof : nullptr);
    if (!monitor.empty())
        p->interface = make_transform(profile({}), dst, RenderingIntent::Relative, false);
    if (!config.working.empty()) {
        Profile lab(ColorSyncProfileCreateWithName(kColorSyncGenericLabProfile));
        p->lab_out = make_transform(src, lab, RenderingIntent::Relative, false);
        p->lab_in = make_transform(lab, src, RenderingIntent::Relative, false);
    }
    if (proof && inspect_icc(config.proof) == ProfileSpace::CMYK) {
        p->ink_out = make_transform(src, proof, mode, bpc);
        p->ink_in = make_transform(proof, src, mode, bpc);
    }
#elif defined(RETAS_USE_LCMS)
    auto source = profile(config.working), dest = profile(monitor);
    int intents[] = {INTENT_RELATIVE_COLORIMETRIC, INTENT_PERCEPTUAL, INTENT_SATURATION, INTENT_ABSOLUTE_COLORIMETRIC};
    auto mode = intents[unsigned(config.intent)];
    auto flags = config.compensate_black ? cmsFLAGS_BLACKPOINTCOMPENSATION : 0;
    Profile proof;
    if (!config.proof.empty())
        proof = profile(config.proof);
    if (!monitor.empty()) {
        auto rgb = profile({});
        p->interface.reset(cmsCreateTransform(rgb.get(), TYPE_RGBA_8, dest.get(), TYPE_RGBA_8,
                                              INTENT_RELATIVE_COLORIMETRIC, cmsFLAGS_COPY_ALPHA));
        if (!p->interface)
            throw std::invalid_argument("Incompatible ICC profile");
    }
    if (!config.working.empty() || config.preview || !monitor.empty()) {
        if (config.preview)
            p->art.reset(cmsCreateProofingTransform(source.get(), TYPE_RGBA_8, dest.get(), TYPE_RGBA_8, proof.get(),
                                                    mode, INTENT_RELATIVE_COLORIMETRIC,
                                                    flags | cmsFLAGS_COPY_ALPHA | cmsFLAGS_SOFTPROOFING));
        else
            p->art.reset(cmsCreateTransform(source.get(), TYPE_RGBA_8, dest.get(), TYPE_RGBA_8, mode,
                                            flags | cmsFLAGS_COPY_ALPHA));
        if (!p->art)
            throw std::invalid_argument("Incompatible ICC profile");
    }
    if (proof && inspect_icc(config.proof) == ProfileSpace::CMYK) {
        p->ink_out.reset(cmsCreateTransform(source.get(), TYPE_RGB_8, proof.get(), TYPE_CMYK_8, mode, flags));
        p->ink_in.reset(cmsCreateTransform(proof.get(), TYPE_CMYK_8, source.get(), TYPE_RGB_8, mode, flags));
        if (!p->ink_out || !p->ink_in)
            throw std::invalid_argument("Incompatible CMYK profile");
    }
#else
    (void)monitor;
    if (!config.working.empty() || config.preview)
        throw std::invalid_argument("This build supports only sRGB");
#endif
    transforms_ = std::move(p);
    images_.clear();
}
bool DisplayColors::managed() const {
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    return transforms_ && bool(transforms_->art);
#else
    return false;
#endif
}
bool DisplayColors::profiled_cmyk() const {
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    return transforms_ && bool(transforms_->ink_in) && bool(transforms_->ink_out);
#else
    return false;
#endif
}
Channels DisplayColors::coordinates(ColorModel m, unsigned rgb, double hue) const {
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    std::uint8_t src[] = {std::uint8_t(rgb >> 16), std::uint8_t(rgb >> 8), std::uint8_t(rgb), 255};
    if (m == ColorModel::CMYK && profiled_cmyk()) {
        std::uint8_t dst[4]{};
#ifdef __APPLE__
        convert_pixels(transforms_->ink_out, src, dst, 1, 1, kColorSyncAlphaLast, kColorSyncAlphaNone);
#else
        cmsDoTransform(transforms_->ink_out.get(), src, dst, 1);
#endif
        return {dst[0] * 100. / 255, dst[1] * 100. / 255, dst[2] * 100. / 255, dst[3] * 100. / 255};
    }
#ifdef __APPLE__
    if (m == ColorModel::Lab && transforms_ && transforms_->lab_out) {
        std::uint16_t l[3]{};
        if (!ColorSyncTransformConvert(transforms_->lab_out.get(), 1, 1, l, kColorSync16BitInteger, kColorSyncAlphaNone,
                                       6, src, kColorSync8BitInteger, kColorSyncAlphaLast, 4, nullptr))
            throw std::runtime_error("ColorSync Lab conversion failed");
        // ColorSync places neutral a* and b* halfway through the 16-bit range.
        return {l[0] * 100. / 65535., l[1] / 257. - 127.5, l[2] / 257. - 127.5};
    }
#endif
#endif
    return color_coordinates(m, rgb, hue);
}
unsigned DisplayColors::rgb(ColorModel m, Channels values, bool* clipped) const {
    if (clipped)
        *clipped = false;
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    std::uint8_t dst[4]{};
    if (m == ColorModel::CMYK && profiled_cmyk()) {
        std::uint8_t src[] = {byte(values[0] / 100), byte(values[1] / 100), byte(values[2] / 100),
                              byte(values[3] / 100)};
#ifdef __APPLE__
        convert_pixels(transforms_->ink_in, src, dst, 1, 1, kColorSyncAlphaNone, kColorSyncAlphaLast);
#else
        cmsDoTransform(transforms_->ink_in.get(), src, dst, 1);
#endif
        return unsigned(dst[0]) << 16 | unsigned(dst[1]) << 8 | dst[2];
    }
#ifdef __APPLE__
    if (m == ColorModel::Lab && transforms_ && transforms_->lab_in) {
        auto word = [](double n) { return std::uint16_t(std::round(std::clamp(n, 0., 1.) * 65535)); };
        const std::uint16_t l[] = {word(values[0] / 100), word((values[1] + 127.5) / 255),
                                   word((values[2] + 127.5) / 255)};
        if (!ColorSyncTransformConvert(transforms_->lab_in.get(), 1, 1, dst, kColorSync8BitInteger, kColorSyncAlphaLast,
                                       4, l, kColorSync16BitInteger, kColorSyncAlphaNone, 6, nullptr))
            throw std::runtime_error("ColorSync RGB conversion failed");
        return unsigned(dst[0]) << 16 | unsigned(dst[1]) << 8 | dst[2];
    }
#endif
#endif
    return color_rgb(m, values, clipped);
}
std::vector<std::uint8_t> DisplayColors::convert(std::span<const std::uint8_t> rgba, bool chrome) const {
    if (rgba.size() % 4)
        throw std::invalid_argument("Expected RGBA pixels");
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    if (transforms_ && !rgba.empty()) {
        const auto& t = chrome ? transforms_->interface : transforms_->art;
        if (t) {
            std::vector<std::uint8_t> out(rgba.size());
            convert_pixels(t, rgba.data(), out.data(), rgba.size() / 4, 1);
            return out;
        }
    }
#endif
    return {rgba.begin(), rgba.end()};
}
ui::Picture DisplayColors::picture(const ui::Picture& source) {
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    if (managed()) {
        auto& item = images_[source];
        if (!item.picture) {
            auto result = std::make_shared<ui::Image>(source->width, source->height);
            convert_pixels(transforms_->art, source->rgba.data(), result->rgba.data(), source->width, source->height);
            item.picture = std::move(result);
        }
        item.visible = true;
        return item.picture;
    }
#endif
    return source;
}
void DisplayColors::present(ui::Frame& frame, const std::function<DisplayColors&(std::uint64_t)>& source,
                            bool playback) {
#if defined(__APPLE__) || defined(RETAS_USE_LCMS)
    if (!managed() && !source)
        return;
    const bool full =
        std::ranges::any_of(frame.damage, [&](auto r) { return r.clipped(frame.viewport) == frame.viewport; });
    // Cached frames can outlive their onscreen use by many minutes. Only
    // keep converted copies that survived the last full repaint. Partial
    // paints must not discard textures belonging to an undamaged pane.
    std::vector<DisplayColors*> used;
    auto begin = [&](DisplayColors& colors) {
        if (std::ranges::find(used, &colors) != used.end())
            return;
        used.push_back(&colors);
        if (full)
            for (auto& [key, image] : colors.images_)
                image.visible = false;
    };
    begin(*this);
    const bool transform_ui = managed();
    auto well = [&](ui::Color& color, bool content) {
        if (!transform_ui)
            return;
        auto& cache = transforms_->wells;
        auto& t = content ? transforms_->art : transforms_->interface;
        if (!t || !color.a)
            return;
        std::uint8_t src[] = {byte(color.r), byte(color.g), byte(color.b), 255}, dst[4]{};
        unsigned rgb = unsigned(src[0]) << 16 | unsigned(src[1]) << 8 | src[2];
        auto [it, inserted] = cache.try_emplace({content, rgb});
        if (inserted) {
            convert_pixels(t, src, dst, 1, 1);
            it->second = {dst[0] / 255.f, dst[1] / 255.f, dst[2] / 255.f, 1};
        }
        float a = color.a;
        color = it->second;
        color.a = a;
    };
    if (full && transforms_)
        for (auto& [_, image] : transforms_->gallery)
            image.visible = false;
    for (auto& draw : frame.draws) {
        if (draw.image && draw.color_space == gallery_source) {
            if (transforms_ && transforms_->interface) {
                auto& item = transforms_->gallery[draw.image];
                if (!item.picture) {
                    auto out = std::make_shared<ui::Image>(draw.image->width, draw.image->height);
                    convert_pixels(transforms_->interface, draw.image->rgba.data(), out->rgba.data(), out->width,
                                   out->height);
                    item.picture = std::move(out);
                }
                item.visible = true;
                draw.image = item.picture;
            }
        } else if (draw.image && draw.image->color_space) {
            auto& colors = source && draw.color_space ? source(draw.color_space) : *this;
            begin(colors);
            if (colors.managed() && (draw.image->compute || (playback && draw.image->rgba.size() >= 256 * 1024)) &&
                (draw.kind == ui::Primitive::Image || draw.kind == ui::Primitive::Multiply))
                draw.color_cube = colors.transforms_->playback_cube();
            else
                draw.image = colors.picture(draw.image);
        } else
            well(draw.fill, draw.color_space != 0);
        well(draw.border, false);
        well(draw.glass_base, false);
    }
    if (transforms_)
        std::erase_if(transforms_->gallery,
                      [&](auto& item) { return item.first.expired() || (full && !item.second.visible); });
    for (auto* colors : used)
        std::erase_if(colors->images_,
                      [&](auto& item) { return item.first.expired() || (full && !item.second.visible); });
#else
    (void)frame;
    (void)source;
    (void)playback;
#endif
}
}  // namespace retas::studio
