#include "decoder.hpp"
#import <AVFoundation/AVFoundation.h>
#import <Accelerate/Accelerate.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace retas::studio::media {
namespace {
void check(bool b) {
    if (!b)
        throw std::runtime_error("media.decode");
}
struct Sample {
    CMSampleBufferRef buffer{};
    ~Sample() {
        if (buffer)
            CFRelease(buffer);
    }
};
struct Lock {
    CVPixelBufferRef pixels;
    explicit Lock(CVPixelBufferRef p) : pixels(p) {
        check(p && CVPixelBufferLockBaseAddress(p, kCVPixelBufferLock_ReadOnly) == kCVReturnSuccess);
    }
    ~Lock() { CVPixelBufferUnlockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly); }
};
struct Stream {
    AVAssetReader* reader{};
    AVAssetReaderTrackOutput* output{};
    ~Stream() { [reader cancelReading]; }
    void seek(AVAsset* asset, AVAssetTrack* track, NSDictionary* settings, CMTime time) {
        [reader cancelReading];
        reader = [[AVAssetReader alloc] initWithAsset:asset error:nil];
        check(reader != nil);
        output = [[AVAssetReaderTrackOutput alloc] initWithTrack:track outputSettings:settings];
        output.alwaysCopiesSampleData = NO;
        check([reader canAddOutput:output]);
        [reader addOutput:output];
        reader.timeRange = CMTimeRangeMake(time, kCMTimePositiveInfinity);
        check([reader startReading]);
    }
    CMSampleBufferRef read() {
        auto sample = [output copyNextSampleBuffer];
        check(sample || reader.status == AVAssetReaderStatusCompleted);
        return sample;
    }
};
spiderui::Picture pixels(CVPixelBufferRef buf, CGAffineTransform transform) {
    Lock lock(buf);
    auto w = CVPixelBufferGetWidth(buf), h = CVPixelBufferGetHeight(buf), row = CVPixelBufferGetBytesPerRow(buf);
    check(w && h && w <= INT_MAX && h <= INT_MAX && row >= 4 * w &&
          CVPixelBufferGetPixelFormatType(buf) == kCVPixelFormatType_32BGRA);
    auto source = static_cast<std::uint8_t*>(CVPixelBufferGetBaseAddress(buf));
    check(source);
    const bool swap = std::abs(transform.b) > std::abs(transform.a);
    auto image = std::make_shared<spiderui::Image>(swap ? h : w, swap ? w : h);
    image->color_space = 1;
    if (!swap && transform.a > 0 && transform.d > 0) {
        vImage_Buffer from{source, h, w, row}, to{image->rgba.data(), h, w, 4 * w};
        const std::uint8_t order[]{2, 1, 0, 3};
        check(vImagePermuteChannels_ARGB8888(&from, &to, order, kvImageNoFlags) == kvImageNoError);
    } else {
        for (std::size_t y = 0; y < h; ++y)
            for (std::size_t x = 0; x < w; ++x) {
                const auto tx = swap ? (transform.c < 0 ? h - 1 - y : y) : (transform.a < 0 ? w - 1 - x : x);
                const auto ty = swap ? (transform.b < 0 ? w - 1 - x : x) : (transform.d < 0 ? h - 1 - y : y);
                auto dest = image->rgba.data() + 4 * (ty * image->width + tx);
                auto src = source + y * row + 4 * x;
                dest[0] = src[2];
                dest[1] = src[1];
                dest[2] = src[0];
                dest[3] = src[3];
            }
    }
    return image;
}
class AppleSource final : public Decoder {
    AVURLAsset* asset{};
    AVAssetTrack* image{};
    AVAssetTrack* sound{};
    CGAffineTransform transform{};
    MediaInfo description;
    Stream video_, audio_;
    spiderui::Picture current;
    double begin{}, end{};
    std::vector<float> block;
    std::int64_t base{}, cursor{-1};

public:
    explicit AppleSource(const std::filesystem::path& path) {
        @autoreleasepool {
            if (!path.is_absolute() || !std::filesystem::is_regular_file(path))
                throw std::runtime_error("media.missing");
            auto url = [NSURL fileURLWithFileSystemRepresentation:path.c_str() isDirectory:NO relativeToURL:nil];
            asset = [AVURLAsset URLAssetWithURL:url options:@{AVURLAssetPreferPreciseDurationAndTimingKey : @YES}];
            check(asset && !asset.hasProtectedContent);
            description.seconds = CMTimeGetSeconds(asset.duration);
            image = [asset tracksWithMediaType:AVMediaTypeVideo].firstObject;
            sound = [asset tracksWithMediaType:AVMediaTypeAudio].firstObject;
            if (image) {
                transform = image.preferredTransform;
                auto size = CGRectApplyAffineTransform({{}, image.naturalSize}, transform).size;
                check(size.width >= 1 && size.height >= 1 && size.width <= INT_MAX && size.height <= INT_MAX);
                description.width = unsigned(std::lround(size.width));
                description.height = unsigned(std::lround(size.height));
            }
            description.audio = bool(sound);
            check((image || sound) && std::isfinite(description.seconds) && description.seconds > 0);
        }
    }
    MediaInfo info() const override { return description; }
    spiderui::Picture video(double t) override {
        @autoreleasepool {
            if (!image || !(t >= 0 && t < description.seconds))
                return {};
            // Start before the requested presentation time. Seeking directly
            // to a fractional frame can trim away the sample that straddles it,
            // returning a different picture from a sequential read.
            constexpr auto epsilon = 1e-8;
            if (current && t + epsilon >= begin && t + epsilon < end)
                return current;
            if (!video_.reader || t + epsilon < begin || t > end + std::max(.18, end - begin)) {
                video_.seek(
                    asset, image,
                    @{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)},
                    CMTimeMakeWithSeconds(std::max(0., t - .125), 600000));
                current.reset();
            }
            for (;;) {
                Sample b{video_.read()};
                if (!b.buffer) {
                    current.reset();
                    video_.reader = nil;
                    video_.output = nil;
                    return {};
                }
                if (!CMSampleBufferGetNumSamples(b.buffer))
                    continue;
                auto point = CMSampleBufferGetPresentationTimeStamp(b.buffer);
                auto duration = CMSampleBufferGetDuration(b.buffer);
                if (!CMTIME_IS_NUMERIC(duration) || duration.value <= 0)
                    duration = image.minFrameDuration;
                const auto start = CMTimeGetSeconds(point);
                auto finish = CMTimeGetSeconds(CMTimeAdd(point, duration));
                if (!std::isfinite(start))
                    continue;
                if (!std::isfinite(finish) || finish <= start)
                    finish = start + 1. / std::max(1., double(image.nominalFrameRate));
                if (t + epsilon >= finish)
                    continue;
                // A rejected packet must not retag an older displayed image.
                current = pixels(CMSampleBufferGetImageBuffer(b.buffer), transform);
                begin = start;
                end = finish;
                return current;
            }
        }
    }
    void audio(std::int64_t first, std::span<float> out) override {
        @autoreleasepool {
            std::ranges::fill(out, 0.f);
            if (!sound || first < 0 || double(first) / rate >= description.seconds)
                return;
            check(out.size() % channels == 0);
            if (first != cursor) {
                NSDictionary* options = @{
                    AVFormatIDKey : @(kAudioFormatLinearPCM),
                    AVSampleRateKey : @(rate),
                    AVNumberOfChannelsKey : @(channels),
                    AVLinearPCMBitDepthKey : @32,
                    AVLinearPCMIsFloatKey : @YES,
                    AVLinearPCMIsBigEndianKey : @NO,
                    AVLinearPCMIsNonInterleaved : @NO
                };
                audio_.seek(asset, sound, options, CMTimeMake(first, rate));
                block.clear();
                cursor = first;
            }
            while (!out.empty()) {
                if (block.empty() || cursor >= base + std::int64_t(block.size() / channels)) {
                    Sample s{audio_.read()};
                    if (!s.buffer)
                        break;
                    auto n = CMSampleBufferGetNumSamples(s.buffer);
                    if (!n)
                        continue;
                    auto time = CMSampleBufferGetPresentationTimeStamp(s.buffer);
                    check(CMTIME_IS_NUMERIC(time) && n > 0);
                    base = CMTimeConvertScale(time, rate, kCMTimeRoundingMethod_Default).value;
                    auto data = CMSampleBufferGetDataBuffer(s.buffer);
                    check(data && CMBlockBufferGetDataLength(data) == std::size_t(n) * channels * sizeof(float));
                    block.resize(std::size_t(n) * channels);
                    check(CMBlockBufferCopyDataBytes(data, 0, block.size() * sizeof(float), block.data()) == noErr);
                    continue;
                }
                auto offset = cursor - base;
                auto count = std::min<std::int64_t>(
                    out.size() / channels, offset < 0 ? -offset : std::int64_t(block.size() / channels) - offset);
                if (offset >= 0)
                    std::copy_n(block.begin() + offset * channels, count * channels, out.begin());
                out = out.subspan(count * channels);
                cursor += count;
            }
        }
    }
};
}  // namespace
std::unique_ptr<Decoder> open(const std::filesystem::path& file) {
    return std::make_unique<AppleSource>(file);
}
}  // namespace retas::studio::media
