#include "movie_writer.hpp"
#import <AVFoundation/AVFoundation.h>
#import <Accelerate/Accelerate.h>
#import <VideoToolbox/VideoToolbox.h>
#include <chrono>
#include <future>
#include <atomic>
#include <thread>

namespace retas::studio::media {
namespace {
template <class T> struct Owned {
    T ref{};
    ~Owned() {
        if (ref)
            CFRelease(ref);
    }
    Owned() = default;
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
};
class AppleMp4 final : public MovieWriter {
    MovieSpec spec;
    std::stop_token stop;
    AVAssetWriter* writer{};
    AVAssetWriterInput *video{}, *audio{};
    AVAssetWriterInputPixelBufferAdaptor* adapter{};
    Owned<CMAudioFormatDescriptionRef> pcm;
    Owned<CVPixelBufferRef> last;
    std::int64_t frames{}, samples{};
    std::future<void> audio_worker;
    std::atomic_bool abandoning{};
    void check(bool ok) const {
        if (ok)
            return;
        auto* error = writer.error;
        if (error.localizedDescription.UTF8String)
            throw std::runtime_error(error.localizedDescription.UTF8String);
        encoded(false);
    }
    void submit(AVAssetWriterInput* input) {
        // This wait is confined to the export worker. Back pressure from the
        // encoder must not stall input events or accumulate decoded artwork.
        while (!input.readyForMoreMediaData) {
            poll_export(stop);
            if (abandoning.load())
                throw std::runtime_error("movie.cancelled");
            if (input == video && audio_worker.valid() &&
                audio_worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                audio_worker.get();
            check(writer.status == AVAssetWriterStatusWriting);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        poll_export(stop);
    }
    void sound(std::span<const float> block) {
        if (block.empty())
            return;
        submit(audio);
        const auto n = block.size() / channels;
        const auto bytes = block.size_bytes();
        Owned<CMBlockBufferRef> data;
        check(CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, bytes, kCFAllocatorDefault, nullptr, 0,
                                                 bytes, 0, &data.ref) == noErr);
        check(CMBlockBufferReplaceDataBytes(block.data(), data.ref, 0, bytes) == noErr);
        const std::size_t stride = sizeof(float) * channels;
        const CMSampleTimingInfo clock{CMTimeMake(1, rate), CMTimeMake(samples, rate), kCMTimeInvalid};
        Owned<CMSampleBufferRef> sample;
        check(CMSampleBufferCreateReady(kCFAllocatorDefault, data.ref, pcm.ref, n, 1, &clock, 1, &stride,
                                        &sample.ref) == noErr);
        check([audio appendSampleBuffer:sample.ref]);
        samples += n;
    }

public:
    AppleMp4(const std::filesystem::path& file, MovieSpec size, std::stop_token token) : spec(size), stop(token) {
        @autoreleasepool {
            auto url = [NSURL fileURLWithFileSystemRepresentation:file.c_str() isDirectory:NO relativeToURL:nil];
            NSError* error = nil;
            writer = [[AVAssetWriter alloc] initWithURL:url fileType:AVFileTypeMPEG4 error:&error];
            if (!writer && error.localizedDescription.UTF8String)
                throw std::runtime_error(error.localizedDescription.UTF8String);
            check(writer != nil);
            auto compression =
                [@{AVVideoExpectedSourceFrameRateKey : @(spec.fps),
                   AVVideoAllowFrameReorderingKey : @NO} mutableCopy];
            if (spec.output.kbps)
                compression[AVVideoAverageBitRateKey] = @(spec.output.kbps * 1000u);
            auto settings = [@{
                AVVideoCodecKey : AVVideoCodecTypeH264,
                AVVideoWidthKey : @(spec.width),
                AVVideoHeightKey : @(spec.height),
                AVVideoCompressionPropertiesKey : compression
            } mutableCopy];
#if TARGET_OS_OSX
            if (spec.output.encoder == Encoder::Hardware)
                settings[AVVideoEncoderSpecificationKey] =
                    @{(__bridge NSString*)kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder : @YES};
#endif
            check([writer canApplyOutputSettings:settings forMediaType:AVMediaTypeVideo]);
            video = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
            video.mediaTimeScale = spec.fps;
            auto attr = @{
                (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
                (id)kCVPixelBufferWidthKey : @(spec.width),
                (id)kCVPixelBufferHeightKey : @(spec.height),
                (id)kCVPixelBufferIOSurfacePropertiesKey : @{}
            };
            adapter =
                [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:video
                                                                                 sourcePixelBufferAttributes:attr];
            check([writer canAddInput:video]);
            [writer addInput:video];
            if (spec.audio) {
                AudioStreamBasicDescription format{};
                format.mSampleRate = rate;
                format.mFormatID = kAudioFormatLinearPCM;
                format.mFormatFlags = kAudioFormatFlagsNativeFloatPacked;
                format.mFramesPerPacket = 1;
                format.mBytesPerFrame = format.mBytesPerPacket = sizeof(float) * channels;
                format.mChannelsPerFrame = channels;
                format.mBitsPerChannel = 8 * sizeof(float);
                check(CMAudioFormatDescriptionCreate(kCFAllocatorDefault, &format, 0, nullptr, 0, nullptr, nullptr,
                                                     &pcm.ref) == noErr);
                auto settings = @{
                    AVFormatIDKey : @(kAudioFormatMPEG4AAC),
                    AVSampleRateKey : @(rate),
                    AVNumberOfChannelsKey : @(channels)
                };
                audio = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio
                                                           outputSettings:settings
                                                         sourceFormatHint:pcm.ref];
                check([writer canAddInput:audio]);
                [writer addInput:audio];
            }
            writer.movieTimeScale = spec.fps * 1000;
            check([writer startWriting]);
            [writer startSessionAtSourceTime:kCMTimeZero];
            // AVFoundation may stop accepting one stream until the other
            // advances. Each input must be able to progress on its own.
            if (audio)
                audio_worker = std::async(std::launch::async, [this] {
                    @autoreleasepool {
                        for (std::size_t i = 0; i < spec.count; ++i) {
                            @autoreleasepool {
                                poll_export(stop);
                                if (abandoning.load())
                                    return;
                                sound(spec.audio(i));
                            }
                        }
                        [audio markAsFinished];
                    }
                });
        }
    }
    ~AppleMp4() override {
        abandoning.store(true);
        if (audio_worker.valid())
            audio_worker.wait();
        @autoreleasepool {
            if (writer.status == AVAssetWriterStatusWriting)
                [writer cancelWriting];
        }
    }
    void append(std::span<const std::uint8_t> rgba, bool hold) override {
        encoded(rgba.size() == std::size_t(spec.width) * spec.height * 4 && frames < std::int64_t(spec.count));
        @autoreleasepool {
            submit(video);
            if (!hold || !last.ref) {
                if (last.ref) {
                    CFRelease(last.ref);
                    last.ref = nullptr;
                }
                auto pool = adapter.pixelBufferPool;
                check(pool &&
                      CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &last.ref) == kCVReturnSuccess);
                check(CVPixelBufferLockBaseAddress(last.ref, 0) == kCVReturnSuccess);
                const auto rows = vImagePixelCount(spec.height), cols = vImagePixelCount(spec.width);
                vImage_Buffer source{const_cast<std::uint8_t*>(rgba.data()), rows, cols, cols * 4};
                vImage_Buffer dest{CVPixelBufferGetBaseAddress(last.ref), rows, cols,
                                   CVPixelBufferGetBytesPerRow(last.ref)};
                const std::uint8_t order[]{2, 1, 0, 3};
                auto status = vImagePermuteChannels_ARGB8888(&source, &dest, order, kvImageNoFlags);
                CVPixelBufferUnlockBaseAddress(last.ref, 0);
                check(status == kvImageNoError);
            }
            check([adapter appendPixelBuffer:last.ref withPresentationTime:CMTimeMake(frames, spec.fps)]);
            ++frames;
        }
    }
    void finish() override {
        @autoreleasepool {
            poll_export(stop);
            check(frames == std::int64_t(spec.count));
            [video markAsFinished];
            if (audio_worker.valid())
                audio_worker.get();
            [writer endSessionAtSourceTime:CMTimeMake(frames, spec.fps)];
            auto done = dispatch_semaphore_create(0);
            [writer finishWritingWithCompletionHandler:^{
              dispatch_semaphore_signal(done);
            }];
            dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
            poll_export(stop);
            check(writer.status == AVAssetWriterStatusCompleted);
        }
    }
};
}  // namespace
std::unique_ptr<MovieWriter> native_mp4(const std::filesystem::path& file, MovieSpec spec, std::stop_token stop) {
    return std::make_unique<AppleMp4>(file, spec, stop);
}
}  // namespace retas::studio::media
