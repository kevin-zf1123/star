#include "image.hpp"
#import <Foundation/Foundation.h>
#import <TargetConditionals.h>
#if TARGET_OS_IOS
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#endif
#import <ImageIO/ImageIO.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Accelerate/Accelerate.h>
#include <algorithm>
#include <stdexcept>

namespace retas::studio::media {
namespace {
NSURL* url_for(const fs::path& path) {
    return [NSURL fileURLWithFileSystemRepresentation:path.c_str() isDirectory:NO relativeToURL:nil];
}
template <class T> struct Core {
    T value;
    ~Core() {
        if (value)
            CFRelease(value);
    }
};
}  // namespace
spiderui::Picture system_image(const fs::path& file) {
    return system_thumbnail(file, 0);
}
static spiderui::Picture decode(CGImageSourceRef input, unsigned edge) {
    @autoreleasepool {
        Core source{input};
        if (!source.value || !CGImageSourceGetCount(source.value))
            return {};
        NSDictionary* attrs = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source.value, 0, nullptr));
        auto w = [attrs[(__bridge NSString*)kCGImagePropertyPixelWidth] unsignedIntegerValue];
        auto h = [attrs[(__bridge NSString*)kCGImagePropertyPixelHeight] unsignedIntegerValue];
        if (!w || !h || w > INT_MAX || h > INT_MAX)
            return {};
        // Fit thumbnails during decode. A full-size request never uses a
        // small embedded JPEG preview. Both paths respect EXIF orientation.
        const auto longest = std::max(w, h);
        auto* options = @{
            (__bridge NSString*)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
            (__bridge NSString*)kCGImageSourceCreateThumbnailWithTransform : @YES,
            (__bridge NSString*)kCGImageSourceShouldCacheImmediately : @YES,
            (__bridge NSString*)
            kCGImageSourceThumbnailMaxPixelSize : @(edge ? std::min<NSUInteger>(longest, edge) : longest)
        };
        Core image{CGImageSourceCreateThumbnailAtIndex(source.value, 0, (__bridge CFDictionaryRef)options)};
        if (!image.value)
            return {};
        const auto width = CGImageGetWidth(image.value), height = CGImageGetHeight(image.value);
        if (!width || !height || width > INT_MAX || height > INT_MAX)
            return {};
        auto result = std::make_shared<spiderui::Image>(width, height);
        result->color_space = 1;
        Core colors{CGColorSpaceCreateWithName(kCGColorSpaceSRGB)};
        Core context{
            CGBitmapContextCreate(result->rgba.data(), width, height, 8, width * 4, colors.value,
                                  unsigned(kCGImageAlphaPremultipliedLast) | unsigned(kCGBitmapByteOrder32Big))};
        if (!context.value)
            return {};
        CGContextSetBlendMode(context.value, kCGBlendModeCopy);
        CGContextDrawImage(context.value, CGRectMake(0, 0, width, height), image.value);
        vImage_Buffer pixels{result->rgba.data(), height, width, width * 4};
        if (vImageUnpremultiplyData_RGBA8888(&pixels, &pixels, kvImageNoFlags) != kvImageNoError)
            throw std::runtime_error("reference.invalid");
        return result;
    }
}
spiderui::Picture system_thumbnail(const fs::path& file, unsigned edge) {
    @autoreleasepool {
        return decode(CGImageSourceCreateWithURL((__bridge CFURLRef)url_for(file), nullptr), edge);
    }
}
std::uint64_t clipboard_revision() {
#if TARGET_OS_IOS
    return UIPasteboard.generalPasteboard.changeCount;
#else
    return NSPasteboard.generalPasteboard.changeCount;
#endif
}
namespace {
#if TARGET_OS_IOS
using ImageBoard = UIPasteboard;
#else
using ImageBoard = NSPasteboard;
#endif
ClipboardReader capture_board(ImageBoard* board) {
    @autoreleasepool {
        NSData* data = nil;
#if TARGET_OS_IOS
        for (NSString* type in @[ @"public.png", @"public.tiff", @"public.jpeg", @"public.heic", @"public.gif" ]) {
            if ([board containsPasteboardTypes:@[ type ]]) {
                data = [board dataForPasteboardType:type];
                if (data.length)
                    break;
            }
        }
        if (!data.length && board.hasImages) {
            UIImage* image = board.image;
            if (image)
                data = UIImagePNGRepresentation(image);
        }
#else
        NSString* type = [board availableTypeFromArray:@[
            NSPasteboardTypePNG, NSPasteboardTypeTIFF, @"public.jpeg", @"public.heic", @"com.compuserve.gif"
        ]];
        if (type)
            data = [board dataForType:type];
        if (!data.length && [board canReadObjectForClasses:@[ NSImage.class ] options:@{}]) {
            NSImage* image = [board readObjectsForClasses:@[ NSImage.class ] options:@{}].firstObject;
            if (image)
                data = image.TIFFRepresentation;
        }
#endif
        if (!data.length)
            return {};
        return [saved = [data copy]] {
            @autoreleasepool {
                return decode(CGImageSourceCreateWithData((__bridge CFDataRef)saved, nullptr), 0);
            }
        };
    }
}
}  // namespace
ClipboardReader clipboard_image() {
    return capture_board([ImageBoard generalPasteboard]);
}
Bytes bookmark(const fs::path& path) {
    @autoreleasepool {
        NSData* data = [url_for(path) bookmarkDataWithOptions:NSURLBookmarkCreationMinimalBookmark
                               includingResourceValuesForKeys:nil
                                                relativeToURL:nil
                                                        error:nil];
        if (!data)
            return {};
        auto p = static_cast<const std::uint8_t*>(data.bytes);
        return {p, p + data.length};
    }
}
Access resolve(const fs::path& file, const Bytes& saved) {
    @autoreleasepool {
        if (saved.empty())
            return {file, {}};
        NSData* data = [NSData dataWithBytesNoCopy:const_cast<std::uint8_t*>(saved.data())
                                            length:saved.size()
                                      freeWhenDone:NO];
        BOOL stale = NO;
        NSURL* url = [NSURL URLByResolvingBookmarkData:data
                                               options:NSURLBookmarkResolutionWithoutUI
                                         relativeToURL:nil
                                   bookmarkDataIsStale:&stale
                                                 error:nil];
        if (!url || !url.isFileURL || !url.fileSystemRepresentation)
            return {file, {}};
        Access result{url.fileSystemRepresentation, {}};
        if ([url startAccessingSecurityScopedResource])
            result.scope = std::shared_ptr<void>((__bridge_retained void*)url, [](void* token) {
                @autoreleasepool {
                    NSURL* target = (__bridge_transfer NSURL*)token;
                    [target stopAccessingSecurityScopedResource];
                }
            });
        return result;
    }
}
}  // namespace retas::studio::media
