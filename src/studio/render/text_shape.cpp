#include "text_shape.hpp"
#include <spiderui/text.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#if defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#endif
namespace retas::studio::lettering {
namespace {
#if defined(__APPLE__)
template <class T> struct Owned {
    T value;
    explicit Owned(T v) : value(v) {
        if (!v)
            throw std::runtime_error("type.unreadable");
    }
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
    ~Owned() { CFRelease(value); }
    operator T() const { return value; }
};
Owned<CFStringRef> string(std::string_view value) {
    return Owned<CFStringRef>(CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(value.data()),
                                                      CFIndex(value.size()), kCFStringEncodingUTF8, false));
}
Owned<CFNumberRef> integer(int value) {
    return Owned<CFNumberRef>(CFNumberCreate(nullptr, kCFNumberIntType, &value));
}
Owned<CFDictionaryRef> feature(CFStringRef key, int value) {
    auto number = integer(value);
    const void* keys[]{kCTFontOpenTypeFeatureTag, kCTFontOpenTypeFeatureValue};
    const void* values[]{key, number.value};
    return Owned<CFDictionaryRef>(
        CFDictionaryCreate(nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
}
#endif
}  // namespace
spiderui::Picture shape_run(std::string_view text, float em, std::string_view family, const ToolParameters& style) {
    if (!(em >= 1 && em <= 4096) || text.empty() || text.size() > 65535 ||
        double(text.size()) * em * em > 128. * (1u << 20))
        throw std::invalid_argument("type.dimensions");
#if defined(__APPLE__)
    auto face = string(family.empty() ? "Helvetica" : family);
    const auto liga = feature(CFSTR("liga"), style.ligatures);
    const auto context = feature(CFSTR("calt"), style.alternate);
    const auto kern = feature(CFSTR("kern"), style.kerning);
    const auto half = feature(CFSTR("halt"), style.punctuation);
    const void* features[]{liga.value, context.value, kern.value, half.value};
    Owned<CFArrayRef> switches(CFArrayCreate(nullptr, features, 4, &kCFTypeArrayCallBacks));
    const void* names[]{kCTFontNameAttribute, kCTFontFeatureSettingsAttribute};
    const void* attrs[]{face.value, switches.value};
    Owned<CFDictionaryRef> fontOptions(
        CFDictionaryCreate(nullptr, names, attrs, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
    Owned<CTFontDescriptorRef> descriptor(CTFontDescriptorCreateWithAttributes(fontOptions));
    Owned<CTFontRef> original(CTFontCreateWithFontDescriptor(descriptor, em, nullptr));
    CTFontSymbolicTraits requested =
        (style.font_style & 1 ? kCTFontTraitBold : 0) | (style.font_style & 2 ? kCTFontTraitItalic : 0);
    auto match = requested ? CTFontCreateCopyWithSymbolicTraits(original, em, nullptr, requested, requested) : nullptr;
    Owned<CTFontRef> font(match ? match : static_cast<CTFontRef>(CFRetain(original.value)));
    const auto missing = requested & ~CTFontGetSymbolicTraits(font);
    auto content = string(text);
    const auto use_ligature = integer(style.ligatures);
    const auto zero = integer(0);
    const void* keys[]{kCTFontAttributeName, kCTForegroundColorFromContextAttributeName, kCTLigatureAttributeName,
                       kCTKernAttributeName};
    const void* values[]{font.value, kCFBooleanTrue, use_ligature.value, zero.value};
    Owned<CFDictionaryRef> attributes(CFDictionaryCreate(nullptr, keys, values, style.kerning ? 3 : 4,
                                                         &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks));
    Owned<CFAttributedStringRef> label(CFAttributedStringCreate(nullptr, content, attributes));
    Owned<CTLineRef> line(CTLineCreateWithAttributedString(label));
    CGFloat up = 0, down = 0;
    auto w = CTLineGetTypographicBounds(line, &up, &down, nullptr);
    auto ext = CTLineGetBoundsWithOptions(line, kCTLineBoundsUseGlyphPathBounds);
    const double extra = missing & kCTFontTraitItalic ? .21 * em : 0.;
    const auto pad = std::ceil(std::max(0., -double(ext.origin.x)));
    const double width = std::ceil(std::max(w, double(CGRectGetMaxX(ext))) + pad + extra) + 2;
    const double height = std::ceil(up + down) + 2;
    if (!(width >= 1 && height >= 1 && width * height <= 32. * (1 << 20)))
        throw std::invalid_argument("type.dimensions");
    auto mask = std::make_shared<spiderui::Image>(unsigned(width), unsigned(height));
    Owned<CGColorSpaceRef> rgb(CGColorSpaceCreateDeviceRGB());
    Owned<CGContextRef> cg(
        CGBitmapContextCreate(mask->rgba.data(), mask->width, mask->height, 8, 4 * mask->width, rgb,
                              CGBitmapInfo(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big));
    CGContextSetShouldAntialias(cg, style.text_aa != 2);
    CGContextSetRGBFillColor(cg, 1, 1, 1, 1);
    if (missing & kCTFontTraitBold) {
        CGContextSetRGBStrokeColor(cg, 1, 1, 1, 1);
        CGContextSetLineWidth(cg, std::max(.5f, em * .035f));
        CGContextSetTextDrawingMode(cg, kCGTextFillStroke);
    }
    if (extra)
        CGContextConcatCTM(cg, CGAffineTransformMake(1, 0, .2, 1, 0, 0));
    CGContextSetTextPosition(cg, 1 + pad, 1 + std::ceil(down));
    CTLineDraw(line, cg);
    return mask;
#else
    auto source = spiderui::rasterize_text(text, em, family);
    if (!style.font_style)
        return source;
    unsigned bold = style.font_style & 1 ? unsigned(std::max(1.f, std::round(.035f * em))) : 0;
    unsigned slant = style.font_style & 2 ? unsigned(std::ceil(source->height * .2)) : 0;
    auto mask = std::make_shared<spiderui::Image>(source->width + bold + slant, source->height);
    for (unsigned y = 0; y < source->height; ++y) {
        const auto shift = slant * (source->height - 1 - y) / source->height;
        for (unsigned x = 0; x < source->width; ++x) {
            auto opacity = source->rgba[(std::size_t(y) * source->width + x) * 4 + 3];
            if (!opacity)
                continue;
            for (unsigned v = 0; v <= bold; ++v) {
                auto& a = mask->rgba[(std::size_t(y) * mask->width + x + shift + v) * 4 + 3];
                a = std::max(a, opacity);
            }
        }
    }
    return mask;
#endif
}
}  // namespace retas::studio::lettering
