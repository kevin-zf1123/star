#include "recording_codec.hpp"
#import <Accelerate/Accelerate.h>
#import <Foundation/Foundation.h>
#import <VideoToolbox/VideoToolbox.h>
#include <memory>
#include <algorithm>
#include <cstring>

namespace retas::studio::media {
namespace {
template <class T> struct Handle {
    T value{};
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { reset(); }
    void reset() {
        if (value)
            CFRelease(value);
        value = nullptr;
    }
};
struct Locked {
    CVPixelBufferRef image;
    CVPixelBufferLockFlags flags;
    Locked(CVPixelBufferRef p, CVPixelBufferLockFlags f) : image(p), flags(f) {
        encoded(CVPixelBufferLockBaseAddress(p, f) == kCVReturnSuccess);
    }
    ~Locked() { CVPixelBufferUnlockBaseAddress(image, flags); }
    unsigned char* pixels() const { return static_cast<unsigned char*>(CVPixelBufferGetBaseAddress(image)); }
    std::size_t stride() const { return CVPixelBufferGetBytesPerRow(image); }
};
// Both directions exchange R and B. Only the encoder's private pool buffer
// can be padded or written to, never the drawing shared with the editor.
void exchange(const unsigned char* from, std::size_t src, unsigned char* to, std::size_t dst, unsigned w, unsigned h) {
    const std::uint8_t order[]{2, 1, 0, 3};
    const vImage_Buffer input{const_cast<unsigned char*>(from), h, w, src}, output{to, h, w, dst};
    encoded(vImagePermuteChannels_ARGB8888(&input, &output, order, kvImageDoNotTile) == kvImageNoError);
}
NSDictionary* pixels(unsigned width, unsigned height) {
    return @{
        (id)kCVPixelBufferWidthKey : @((width + 1) & ~1u),
        (id)kCVPixelBufferHeightKey : @((height + 1) & ~1u),
        (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
        (id)kCVPixelBufferIOSurfacePropertiesKey : @{}
    };
}
class HevcWriter final : public RecordingEncoder {
    Handle<VTCompressionSessionRef> session;
    unsigned w, h;
    std::int64_t index{};

public:
    HevcWriter(unsigned width, unsigned height) : w(width), h(height) {}
    bool start() {
        @autoreleasepool {
            if (VTCompressionSessionCreate(nullptr, (w + 1) & ~1u, (h + 1) & ~1u, kCMVideoCodecType_HEVC, nullptr,
                                           (__bridge CFDictionaryRef)pixels(w, h), nullptr, nullptr, nullptr,
                                           &session.value) != noErr)
                return false;
            // The average is a target. Let the encoder spend more on a
            // new cel and less on frames with only a small stroke.
            const auto average =
                static_cast<int>(std::clamp(static_cast<double>(w) * h * recording_rate * .18, 2000000., 120000000.));
            NSDictionary* properties = @{
                (id)kVTCompressionPropertyKey_AllowFrameReordering : @NO,
                (id)kVTCompressionPropertyKey_ExpectedFrameRate : @(recording_rate),
                (id)kVTCompressionPropertyKey_AverageBitRate : @(average),
                (id)kVTCompressionPropertyKey_MaxKeyFrameInterval : @(recording_rate * 2),
                (id)kVTCompressionPropertyKey_ColorPrimaries : (id)kCVImageBufferColorPrimaries_ITU_R_709_2,
                (id)kVTCompressionPropertyKey_TransferFunction : (id)kCVImageBufferTransferFunction_sRGB,
                (id)kVTCompressionPropertyKey_YCbCrMatrix : (id)kCVImageBufferYCbCrMatrix_ITU_R_709_2,
                (id)kVTCompressionPropertyKey_RealTime : @NO
            };
            return VTSessionSetProperties(session.value, (__bridge CFDictionaryRef)properties) == noErr &&
                   VTCompressionSessionPrepareToEncodeFrames(session.value) == noErr;
        }
    }
    ~HevcWriter() override {
        if (session.value)
            VTCompressionSessionInvalidate(session.value);
    }
    RecordedSample encode(spiderui::Picture image, bool force) override {
        @autoreleasepool {
            encoded(image && image->width == w && image->height == h && image->rgba.size() == std::size_t(w) * h * 4);
            Handle<CVPixelBufferRef> buffer;
            auto pool = VTCompressionSessionGetPixelBufferPool(session.value);
            encoded(pool && CVPixelBufferPoolCreatePixelBuffer(nullptr, pool, &buffer.value) == kCVReturnSuccess);
            encoded(CVPixelBufferGetPixelFormatType(buffer.value) == kCVPixelFormatType_32BGRA &&
                    CVPixelBufferGetWidth(buffer.value) >= w + (w & 1) &&
                    CVPixelBufferGetHeight(buffer.value) >= h + (h & 1));
            {
                Locked target(buffer.value, 0);
                auto* dest = target.pixels();
                const auto stride = target.stride();
                exchange(image->rgba.data(), w * 4, dest, stride, w, h);
                if (w & 1) {
                    for (unsigned y = 0; y < h; ++y) {
                        auto* edge = dest + y * stride + w * 4;
                        std::memcpy(edge, edge - 4, 4);
                    }
                }
                if (h & 1)
                    std::memcpy(dest + h * stride, dest + (h - 1) * stride, (w + (w & 1)) * 4);
            }
            auto frame = std::make_shared<Handle<CMSampleBufferRef>>();
            CVBufferSetAttachment(buffer.value, kCVImageBufferColorPrimariesKey,
                                  kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
            CVBufferSetAttachment(buffer.value, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_sRGB,
                                  kCVAttachmentMode_ShouldPropagate);
            CVBufferSetAttachment(buffer.value, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2,
                                  kCVAttachmentMode_ShouldPropagate);
            NSDictionary* options = force ? @{(id)kVTEncodeFrameOptionKey_ForceKeyFrame : @YES} : nil;
            const auto time = CMTimeMake(index++, recording_rate);
            const auto status = VTCompressionSessionEncodeFrameWithOutputHandler(
                session.value, buffer.value, time, CMTimeMake(1, recording_rate), (__bridge CFDictionaryRef)options,
                nullptr, ^(OSStatus result, VTEncodeInfoFlags flags, CMSampleBufferRef output) {
                  if (result == noErr && !(flags & kVTEncodeInfo_FrameDropped) && output)
                      frame->value = (CMSampleBufferRef)CFRetain(output);
                });
            encoded(status == noErr && VTCompressionSessionCompleteFrames(session.value, time) == noErr &&
                    frame->value);
            auto sample = frame->value;
            auto attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
            const bool sync = !attachments || !CFArrayGetCount(attachments) ||
                              CFDictionaryGetValue((CFDictionaryRef)CFArrayGetValueAtIndex(attachments, 0),
                                                   kCMSampleAttachmentKey_NotSync) != kCFBooleanTrue;
            encoded(!force || sync);
            auto format = CMSampleBufferGetFormatDescription(sample);
            encoded(format != nullptr);
            auto atoms = (CFDictionaryRef)CMFormatDescriptionGetExtension(
                format, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
            auto config = atoms ? (CFDataRef)CFDictionaryGetValue(atoms, CFSTR("hvcC")) : nullptr;
            auto block = CMSampleBufferGetDataBuffer(sample);
            encoded(config && CFGetTypeID(config) == CFDataGetTypeID() && CFDataGetLength(config) > 0 && block);
            RecordedSample result{w, h, sync};
            const auto* data = CFDataGetBytePtr(config);
            result.configuration.assign(data, data + CFDataGetLength(config));
            result.data.resize(CMBlockBufferGetDataLength(block));
            encoded(!result.data.empty() &&
                    CMBlockBufferCopyDataBytes(block, 0, result.data.size(), result.data.data()) == noErr);
            return result;
        }
    }
};

class HevcReader final : public RecordingDecoder {
    Handle<CMVideoFormatDescriptionRef> format;
    Handle<VTDecompressionSessionRef> session;
    Bytes configuration;
    unsigned w{}, h{};
    void reset() {
        if (session.value)
            VTDecompressionSessionInvalidate(session.value);
        session.reset();
        format.reset();
    }

public:
    ~HevcReader() override { reset(); }
    spiderui::Picture decode(const RecordedSample& sample) override {
        @autoreleasepool {
            encoded(sample.hevc() && !sample.data.empty() && sample.width && sample.height && sample.width <= 65534 &&
                    sample.height <= 65534 &&
                    static_cast<std::uint64_t>(sample.width) * sample.height <= 128u * 1024 * 1024);
            if (!session.value || w != sample.width || h != sample.height || sample.configuration != configuration) {
                encoded(sample.key);
                reset();
                w = sample.width;
                h = sample.height;
                configuration = sample.configuration;
                NSData* data = [NSData dataWithBytes:configuration.data() length:configuration.size()];
                NSDictionary* extra = @{
                    (id)kCMFormatDescriptionExtension_ColorPrimaries : (id)kCVImageBufferColorPrimaries_ITU_R_709_2,
                    (id)kCMFormatDescriptionExtension_TransferFunction : (id)kCVImageBufferTransferFunction_sRGB,
                    (id)kCMFormatDescriptionExtension_YCbCrMatrix : (id)kCVImageBufferYCbCrMatrix_ITU_R_709_2,
                    (id)kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms : @{@"hvcC" : data}
                };
                encoded(CMVideoFormatDescriptionCreate(nullptr, kCMVideoCodecType_HEVC, (w + 1) & ~1u, (h + 1) & ~1u,
                                                       (__bridge CFDictionaryRef)extra, &format.value) == noErr);
                encoded(VTDecompressionSessionCreate(nullptr, format.value, nullptr,
                                                     (__bridge CFDictionaryRef)pixels(w, h), nullptr,
                                                     &session.value) == noErr);
            }
            Handle<CMBlockBufferRef> block;
            const auto bytes = sample.data.size();
            encoded(CMBlockBufferCreateWithMemoryBlock(nullptr, nullptr, bytes, kCFAllocatorDefault, nullptr, 0, bytes,
                                                       0, &block.value) == noErr);
            encoded(CMBlockBufferReplaceDataBytes(sample.data.data(), block.value, 0, bytes) == noErr);
            Handle<CMSampleBufferRef> packet;
            encoded(CMSampleBufferCreateReady(nullptr, block.value, format.value, 1, 0, nullptr, 1, &bytes,
                                              &packet.value) == noErr);
            auto output = std::make_shared<Handle<CVImageBufferRef>>();
            const auto status = VTDecompressionSessionDecodeFrameWithOutputHandler(
                session.value, packet.value, 0, nullptr,
                ^(OSStatus result, VTDecodeInfoFlags, CVImageBufferRef image, CMTime, CMTime) {
                  if (result == noErr && image)
                      output->value = (CVImageBufferRef)CFRetain(image);
                });
            encoded(status == noErr && output->value && CVPixelBufferGetWidth(output->value) >= w &&
                    CVPixelBufferGetHeight(output->value) >= h &&
                    CVPixelBufferGetPixelFormatType(output->value) == kCVPixelFormatType_32BGRA);
            auto image = std::make_shared<spiderui::Image>(w, h);
            Locked input(output->value, kCVPixelBufferLock_ReadOnly);
            exchange(input.pixels(), input.stride(), image->rgba.data(), w * 4, w, h);
            return image;
        }
    }
};
}  // namespace
std::unique_ptr<RecordingEncoder> hevc_encoder(unsigned width, unsigned height) {
    auto writer = std::make_unique<HevcWriter>(width, height);
    if (!writer->start())
        return {};
    return writer;
}
std::unique_ptr<RecordingDecoder> hevc_decoder() {
    return std::make_unique<HevcReader>();
}
}  // namespace retas::studio::media
