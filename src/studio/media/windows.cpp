#include "movie_writer.hpp"
#include "decoder.hpp"
#include "image.hpp"
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <SDL3/SDL_surface.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
namespace retas::studio::media {
namespace {
using Microsoft::WRL::ComPtr;
void check(bool v) {
    if (!v)
        throw std::runtime_error("media.decode");
}
void require(HRESULT status) {
    check(SUCCEEDED(status));
}
struct Apartment {
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Apartment() {
        if (init != RPC_E_CHANGED_MODE)
            require(init);
    }
    ~Apartment() {
        if (SUCCEEDED(init))
            CoUninitialize();
    }
};
struct Foundation {
    Apartment com;
    Foundation() { require(MFStartup(MF_VERSION, MFSTARTUP_LITE)); }
    ~Foundation() { MFShutdown(); }
};
constexpr double clock_rate = 10'000'000.;
struct Lock {
    ComPtr<IMFMediaBuffer> owner;
    BYTE* data{};
    DWORD size{};
    explicit Lock(IMFSample* s) {
        require(s->ConvertToContiguousBuffer(&owner));
        require(owner->Lock(&data, nullptr, &size));
    }
    ~Lock() { owner->Unlock(); }
};
struct Stream {
    ComPtr<IMFSourceReader> reader;
    DWORD index;
    bool ended{};
    explicit Stream(const fs::path& path, bool audio)
        : index(audio ? MF_SOURCE_READER_FIRST_AUDIO_STREAM : MF_SOURCE_READER_FIRST_VIDEO_STREAM) {
        ComPtr<IMFAttributes> props;
        require(MFCreateAttributes(&props, 3));
        require(props->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE));
        require(props->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));
        require(MFCreateSourceReaderFromURL(path.c_str(), props.Get(), &reader));
        require(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE));
    }
    bool exists(DWORD stream) const {
        ComPtr<IMFMediaType> type;
        return SUCCEEDED(reader->GetNativeMediaType(stream, 0, &type));
    }
    ComPtr<IMFMediaType> format(bool audio, bool planar = true) {
        require(reader->SetStreamSelection(index, TRUE));
        ComPtr<IMFMediaType> config;
        require(MFCreateMediaType(&config));
        require(config->SetGUID(MF_MT_MAJOR_TYPE, audio ? MFMediaType_Audio : MFMediaType_Video));
        // Prefer the decoder's planar output. Source Reader's thumbnail
        // converter runs even for the intermediate frames that a seek skips.
        if (!audio && planar) {
            ComPtr<IMFMediaType> native;
            UINT32 layout{}, matrix_hint{}, w{}, h{};
            if (SUCCEEDED(reader->GetNativeMediaType(index, 0, &native)) &&
                SUCCEEDED(MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &w, &h)) && !(w % 2) && !(h % 2)) {
                native->GetUINT32(MF_MT_INTERLACE_MODE, &layout);
                native->GetUINT32(MF_MT_YUV_MATRIX, &matrix_hint);
                if ((layout == MFVideoInterlace_Progressive || layout == MFVideoInterlace_Unknown ||
                     layout == MFVideoInterlace_MixedInterlaceOrProgressive) &&
                    (matrix_hint == MFVideoTransferMatrix_BT601 || matrix_hint == MFVideoTransferMatrix_BT709 ||
                     matrix_hint == MFVideoTransferMatrix_Unknown)) {
                    require(config->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
                    if (SUCCEEDED(reader->SetCurrentMediaType(index, nullptr, config.Get())))
                        return current_format();
                }
            }
        }
        require(config->SetGUID(MF_MT_SUBTYPE, audio ? MFAudioFormat_PCM : MFVideoFormat_RGB32));
        if (audio)
            require(config->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16));
        require(reader->SetCurrentMediaType(index, nullptr, config.Get()));
        return current_format();
    }
    ComPtr<IMFMediaType> current_format() const {
        ComPtr<IMFMediaType> selected;
        require(reader->GetCurrentMediaType(index, &selected));
        return selected;
    }
    void seek(double time) {
        PROPVARIANT at{};
        at.vt = VT_I8;
        at.hVal.QuadPart = std::llround(time * clock_rate);
        require(reader->SetCurrentPosition(GUID_NULL, at));
        ended = false;
    }
    template <class FormatChanged> ComPtr<IMFSample> read(LONGLONG& pts, FormatChanged changed) {
        while (!ended) {
            DWORD flags{};
            ComPtr<IMFSample> sample;
            require(reader->ReadSample(index, 0, nullptr, &flags, &pts, &sample));
            check(!(flags & MF_SOURCE_READERF_ERROR));
            // An H.264 reader may finalize its output type on the first
            // decoded sample. Accept the new stride before touching its buffer.
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                changed(current_format());
            ended = flags & MF_SOURCE_READERF_ENDOFSTREAM;
            if (sample)
                return sample;
        }
        return {};
    }
};
class WindowsSource final : public Decoder {
    Foundation mf;
    fs::path file;
    Stream video_;
    std::unique_ptr<Stream> audio_;
    MediaInfo info_;
    unsigned width{}, height{}, rotation{}, sound_rate{}, tracks{};
    LONG stride{};
    bool nv12{};
    SDL_Colorspace yuv{};
    std::vector<std::uint8_t> upright;
    double begin_{}, end_{}, period{};
    spiderui::Picture image;
    std::int64_t cursor{-1}, base{};
    std::vector<std::int16_t> block;
    void prepare_video(const ComPtr<IMFMediaType>& format) {
        GUID type;
        require(format->GetGUID(MF_MT_SUBTYPE, &type));
        nv12 = type == MFVideoFormat_NV12;
        check(nv12 || type == MFVideoFormat_RGB32);
        period = 0;
        rotation = 0;
        require(MFGetAttributeSize(format.Get(), MF_MT_FRAME_SIZE, &width, &height));
        check(width > 0 && height > 0 && width <= INT_MAX / 4 && height <= INT_MAX &&
              std::uint64_t(width) * height <= 128u * 1024 * 1024);
        UINT32 s;
        if (SUCCEEDED(format->GetUINT32(MF_MT_DEFAULT_STRIDE, &s)))
            stride = LONG(s);
        else
            require(MFGetStrideForBitmapInfoHeader(type.Data1, width, &stride));
        check(stride != LONG_MIN && std::abs(stride) >= LONG(nv12 ? width : width * 4));
        if (nv12) {
            check(stride > 0 && !(stride % 2));
            UINT32 matrix = MFVideoTransferMatrix_Unknown, range = MFNominalRange_Unknown;
            format->GetUINT32(MF_MT_YUV_MATRIX, &matrix);
            format->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &range);
            const bool hd =
                matrix == MFVideoTransferMatrix_BT709 || (matrix == MFVideoTransferMatrix_Unknown && height > 576);
            const bool full = range == MFNominalRange_0_255;
            yuv = hd ? (full ? SDL_COLORSPACE_BT709_FULL : SDL_COLORSPACE_BT709_LIMITED)
                     : (full ? SDL_COLORSPACE_BT601_FULL : SDL_COLORSPACE_BT601_LIMITED);
        }
        UINT32 n{}, d{};
        if (SUCCEEDED(MFGetAttributeRatio(format.Get(), MF_MT_FRAME_RATE, &n, &d)) && n && d)
            period = double(d) / n;
        info_.width = width;
        info_.height = height;
        ComPtr<IMFMediaType> original;
        if (SUCCEEDED(video_.reader->GetNativeMediaType(video_.index, 0, &original)))
            original->GetUINT32(MF_MT_VIDEO_ROTATION, &rotation);
        if (rotation == 90 || rotation == 270)
            std::swap(info_.width, info_.height);
    }
    void prepare_audio() {
        audio_ = std::make_unique<Stream>(file, true);
        audio_format(audio_->format(true));
    }
    void audio_format(const ComPtr<IMFMediaType>& format) {
        GUID type;
        require(format->GetGUID(MF_MT_SUBTYPE, &type));
        check(type == MFAudioFormat_PCM);
        require(format->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sound_rate));
        require(format->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &tracks));
        UINT32 bits{};
        require(format->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits));
        check(bits == 16 && sound_rate && tracks);
    }

public:
    explicit WindowsSource(const fs::path& path) : file(path), video_(path, false) {
        PROPVARIANT p{};
        require(video_.reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &p));
        if (p.vt == VT_UI8)
            info_.seconds = double(p.uhVal.QuadPart) / clock_rate;
        PropVariantClear(&p);
        info_.audio = video_.exists(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
        if (video_.exists(video_.index))
            prepare_video(video_.format(false));
        check(info_.seconds > 0 && (info_.audio || info_.video()));
    }
    MediaInfo info() const override { return info_; }
    spiderui::Picture video(double time) override {
        if (!info_.video() || !(time >= 0 && time < info_.seconds))
            return {};
        if (image && time >= begin_ && time < end_)
            return image;
        if (time < begin_ || time > end_ + std::max(.18, period)) {
            video_.seek(std::max(0., time - .125));
            image.reset();
        }
        LONGLONG pts = 0;
        while (auto sample = video_.read(pts, [&](const auto& type) {
            prepare_video(type);
            image.reset();
        })) {
            // MF often labels progressive H.264 as mixed until decoding starts.
            // Keep native deinterlacing for an actual interlaced field.
            UINT32 interlaced{};
            if (nv12 && SUCCEEDED(sample->GetUINT32(MFSampleExtension_Interlaced, &interlaced)) && interlaced) {
                sample.Reset();
                prepare_video(video_.format(false, false));
                check(!nv12);
                video_.seek(std::max(0., time - .125));
                image.reset();
                continue;
            }
            LONGLONG duration = 0;
            sample->GetSampleDuration(&duration);
            const auto start = pts / clock_rate, end = start + (duration > 0 ? duration / clock_rate : period);
            if (std::llround(time * clock_rate) >= std::llround(end * clock_rate) && end > start)
                continue;
            begin_ = start;
            end_ = end;
            Lock input(sample.Get());
            auto row = std::size_t(std::abs(stride));
            auto out = std::make_shared<spiderui::Image>(info_.width, info_.height);
            out->color_space = 1;
            if (nv12) {
                auto needed = std::uint64_t(row) * (height + (height + 1) / 2);
                check(needed <= input.size);
                if (rotation)
                    upright.resize(out->rgba.size());
                auto* target = rotation ? upright.data() : out->rgba.data();
                check(SDL_ConvertPixelsAndColorspace(int(width), int(height), SDL_PIXELFORMAT_NV12, yuv, 0, input.data,
                                                     int(row), SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 0, target,
                                                     int(width) * 4));
                if (!rotation) {
                    image = out;
                    return image;
                }
                row = std::size_t(width) * 4;
            } else
                check(row * (height - 1) + width * 4 <= input.size);
            for (unsigned y = 0; y < height; ++y) {
                auto* src = (nv12 ? upright.data() : input.data) + (stride < 0 ? height - 1 - y : y) * row;
                for (unsigned x = 0; x < width; ++x, src += 4) {
                    std::size_t ox = x, oy = y;
                    if (rotation == 90) {
                        ox = height - 1 - y;
                        oy = x;
                    }
                    if (rotation == 180) {
                        ox = width - 1 - x;
                        oy = height - 1 - y;
                    }
                    if (rotation == 270) {
                        ox = y;
                        oy = width - 1 - x;
                    }
                    auto* dest = out->rgba.data() + (oy * out->width + ox) * 4;
                    dest[0] = src[nv12 ? 0 : 2];
                    dest[1] = src[1];
                    dest[2] = src[nv12 ? 2 : 0];
                    dest[3] = 255;
                }
            }
            image = out;
            return image;
        }
        return {};
    }
    void audio(std::int64_t first, std::span<float> out) override {
        std::ranges::fill(out, 0.f);
        if (!info_.audio || first < 0 || double(first) / rate >= info_.seconds)
            return;
        if (!audio_)
            prepare_audio();
        if (first != cursor) {
            if (cursor >= 0 || first)
                audio_->seek(double(first) / rate);
            cursor = first;
            block.clear();
        }
        while (out.size() >= channels) {
            double target = double(cursor) * sound_rate / rate;
            while (block.empty() || target >= base + std::int64_t(block.size() / tracks)) {
                LONGLONG pts = 0;
                auto sample = audio_->read(pts, [&](const auto& type) {
                    audio_format(type);
                    target = double(cursor) * sound_rate / rate;
                    block.clear();
                });
                if (!sample)
                    return;
                Lock input(sample.Get());
                base = std::llround(pts * (sound_rate / clock_rate));
                check(input.size % (sizeof(std::int16_t) * tracks) == 0);
                block.resize(input.size / sizeof(std::int16_t));
                if (input.size)
                    std::memcpy(block.data(), input.data, input.size);
            }
            if (target >= base) {
                auto index = std::size_t(target - base);
                auto next = std::min(index + 1, block.size() / tracks - 1);
                for (int c = 0; c < channels; ++c) {
                    auto ch = std::min<unsigned>(c, tracks - 1);
                    out[c] = std::lerp(float(block[index * tracks + ch]), float(block[next * tracks + ch]),
                                       float(target - base - index)) /
                             32768.f;
                }
            }
            ++cursor;
            out = out.subspan(channels);
        }
    }
};
// Use Media Foundation on the export thread. The sink receives top-down NV12
// and explicit stream timestamps, independent of the desktop frame rate.
class WindowsMp4 final : public MovieWriter {
    Foundation runtime;
    MovieSpec spec;
    std::stop_token stop;
    ComPtr<IMFSinkWriter> writer;
    DWORD video{}, audio{};
    std::size_t index{};
    std::int64_t samples{};
    Bytes yuv;
    static void ok(HRESULT status) { encoded(SUCCEEDED(status)); }
    static LONGLONG timestamp(std::int64_t n, unsigned scale) { return std::llround(double(n) * clock_rate / scale); }
    ComPtr<IMFMediaType> video_type(bool output) {
        ComPtr<IMFMediaType> t;
        ok(MFCreateMediaType(&t));
        ok(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        ok(t->SetGUID(MF_MT_SUBTYPE, output ? MFVideoFormat_H264 : MFVideoFormat_NV12));
        ok(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
        ok(MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, spec.width, spec.height));
        ok(MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, spec.fps, 1));
        ok(MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
        if (output) {
            const auto average = spec.output.kbps ? std::uint64_t(spec.output.kbps) * 1000
                                                  : std::uint64_t(spec.width) * spec.height * spec.fps / 4;
            ok(t->SetUINT32(MF_MT_AVG_BITRATE, UINT32(std::min<std::uint64_t>(average, UINT32_MAX))));
        } else {
            ok(t->SetUINT32(MF_MT_DEFAULT_STRIDE, spec.width));
            ok(t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT601));
            ok(t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
        }
        return t;
    }
    static ComPtr<IMFMediaType> sound_type(bool output) {
        ComPtr<IMFMediaType> t;
        ok(MFCreateMediaType(&t));
        ok(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio));
        ok(t->SetGUID(MF_MT_SUBTYPE, output ? MFAudioFormat_AAC : MFAudioFormat_PCM));
        ok(t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, channels));
        ok(t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate));
        ok(t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16));
        ok(t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, output ? 16000 : rate * channels * 2));
        if (!output)
            ok(t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, channels * 2));
        return t;
    }
    void send(DWORD stream, const void* src, std::size_t size, LONGLONG start, LONGLONG end) {
        encoded(size > 0 && size <= UINT32_MAX);
        ComPtr<IMFMediaBuffer> buffer;
        ok(MFCreateMemoryBuffer(DWORD(size), &buffer));
        BYTE* data = nullptr;
        ok(buffer->Lock(&data, nullptr, nullptr));
        std::memcpy(data, src, size);
        ok(buffer->Unlock());
        ok(buffer->SetCurrentLength(DWORD(size)));
        ComPtr<IMFSample> sample;
        ok(MFCreateSample(&sample));
        ok(sample->AddBuffer(buffer.Get()));
        ok(sample->SetSampleTime(start));
        ok(sample->SetSampleDuration(end - start));
        ok(writer->WriteSample(stream, sample.Get()));
    }
    void convert(std::span<const std::uint8_t> rgba) {
        const auto area = std::size_t(spec.width) * spec.height;
        encoded(rgba.size() == area * 4);
        yuv.resize(area + area / 2);
        for (int y = 0; y < spec.height; y += 2) {
            poll_export(stop);
            for (int x = 0; x < spec.width; x += 2) {
                int r = 0, g = 0, b = 0;
                for (int row : {0, 1})
                    for (int col : {0, 1}) {
                        const auto i = std::size_t(y + row) * spec.width + x + col;
                        auto p = rgba.data() + i * 4;
                        r += p[0];
                        g += p[1];
                        b += p[2];
                        yuv[i] = std::uint8_t(16 + ((66 * p[0] + 129 * p[1] + 25 * p[2] + 128) >> 8));
                    }
                const auto uv = area + std::size_t(y / 2) * spec.width + x;
                yuv[uv] = std::uint8_t(128 + ((-38 * r - 74 * g + 112 * b + 512) >> 10));
                yuv[uv + 1] = std::uint8_t(128 + ((112 * r - 94 * g - 18 * b + 512) >> 10));
            }
        }
    }

public:
    WindowsMp4(const fs::path& file, MovieSpec size, std::stop_token token) : spec(std::move(size)), stop(token) {
        ComPtr<IMFAttributes> attributes;
        ok(MFCreateAttributes(&attributes, 1));
        ok(attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));
        ok(MFCreateSinkWriterFromURL(file.c_str(), nullptr, attributes.Get(), &writer));
    }
    bool start() {
        // A sink may exist even when H.264 or AAC negotiation is unavailable.
        if (FAILED(writer->AddStream(video_type(true).Get(), &video)) ||
            FAILED(writer->SetInputMediaType(video, video_type(false).Get(), nullptr)))
            return false;
        if (spec.audio && (FAILED(writer->AddStream(sound_type(true).Get(), &audio)) ||
                           FAILED(writer->SetInputMediaType(audio, sound_type(false).Get(), nullptr))))
            return false;
        ok(writer->BeginWriting());
        return true;
    }
    void append(std::span<const std::uint8_t> rgba, bool hold) override {
        poll_export(stop);
        if (!hold || yuv.empty())
            convert(rgba);
        send(video, yuv.data(), yuv.size(), timestamp(index, spec.fps), timestamp(index + 1, spec.fps));
        if (spec.audio) {
            auto channels_in = spec.audio(index);
            std::vector<std::int16_t> pcm(channels_in.size());
            std::ranges::transform(channels_in, pcm.begin(),
                                   [](float x) { return std::int16_t(std::lround(std::clamp(x, -1.f, 1.f) * 32767)); });
            const auto next = samples + std::int64_t(pcm.size() / channels);
            send(audio, pcm.data(), pcm.size() * sizeof(std::int16_t), timestamp(samples, rate), timestamp(next, rate));
            samples = next;
        }
        ++index;
    }
    void finish() override {
        poll_export(stop);
        encoded(index == spec.count);
        ok(writer->Finalize());
    }
};
}  // namespace
std::unique_ptr<MovieWriter> native_mp4(const fs::path& path, MovieSpec spec, std::stop_token stop) {
#ifdef STAR_MOVIE_JPEG
    // Under Wine the first failed AddStream can leave the next one blocked.
    // Use the built-in MP4 writer without starting Media Foundation there.
    if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version"))
        return {};
#endif
    auto writer = std::make_unique<WindowsMp4>(path, std::move(spec), stop);
    if (!writer->start())
        return {};
    return writer;
}
std::unique_ptr<Decoder> open(const fs::path& file) {
    if (!file.is_absolute() || !fs::is_regular_file(file))
        throw std::runtime_error("media.missing");
    return std::make_unique<WindowsSource>(file);
}
static spiderui::Picture read_image(const fs::path& file, Bytes* bytes) {
    Apartment com;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return {};
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICStream> memory;
    if (bytes) {
        if (bytes->empty() || bytes->size() > UINT_MAX || FAILED(factory->CreateStream(&memory)) ||
            FAILED(memory->InitializeFromMemory(bytes->data(), DWORD(bytes->size()))) ||
            FAILED(factory->CreateDecoderFromStream(memory.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
            return {};
    } else if (FAILED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
                                                         WICDecodeMetadataCacheOnDemand, &decoder)))
        return {};
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame)))
        return {};
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || !w || !h || std::uint64_t(w) * h > UINT_MAX / 4)
        return {};
    ComPtr<IWICFormatConverter> converted;
    if (FAILED(factory->CreateFormatConverter(&converted)) ||
        FAILED(converted->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                     WICBitmapPaletteTypeCustom)))
        return {};
    auto picture = std::make_shared<spiderui::Image>(w, h);
    picture->color_space = 1;
    if (FAILED(converted->CopyPixels(nullptr, w * 4, UINT(picture->rgba.size()), picture->rgba.data())))
        return {};
    return picture;
}
spiderui::Picture system_image(const fs::path& file) {
    return read_image(file, nullptr);
}
std::uint64_t clipboard_revision() {
    return GetClipboardSequenceNumber();
}
ClipboardReader clipboard_image() {
    if (!OpenClipboard(nullptr))
        return {};
    struct Close {
        ~Close() { CloseClipboard(); }
    } close;
    const UINT png = RegisterClipboardFormatW(L"PNG");
    for (UINT format : {png, UINT(CF_DIBV5), UINT(CF_DIB)}) {
        if (!format || !IsClipboardFormatAvailable(format))
            continue;
        auto handle = GetClipboardData(format);
        if (!handle)
            continue;
        auto length = GlobalSize(handle);
        if (!length || length > UINT_MAX - 14)
            continue;
        const auto* bytes = static_cast<const std::uint8_t*>(GlobalLock(handle));
        if (!bytes)
            continue;
        struct Unlock {
            HGLOBAL data;
            ~Unlock() { GlobalUnlock(data); }
        } lock{handle};
        Bytes encoded;
        if (format != png) {
            if (length < sizeof(BITMAPINFOHEADER))
                continue;
            BITMAPINFOHEADER info{};
            std::memcpy(&info, bytes, sizeof(info));
            if (info.biSize < sizeof(info) || info.biSize > length || info.biBitCount > 32)
                continue;
            const auto colors = info.biClrUsed         ? std::uint64_t(info.biClrUsed)
                                : info.biBitCount <= 8 ? std::uint64_t(1) << info.biBitCount
                                                       : 0;
            const auto masks = info.biSize == 40 && info.biCompression == BI_BITFIELDS ? 12u : 0u;
            const auto offset = std::uint64_t(info.biSize) + colors * 4 + masks;
            if (offset > length)
                continue;
            BITMAPFILEHEADER head{};
            head.bfType = 0x4d42;
            head.bfSize = DWORD(length + sizeof(head));
            head.bfOffBits = DWORD(offset + sizeof(head));
            encoded.resize(sizeof(head));
            std::memcpy(encoded.data(), &head, sizeof(head));
        }
        encoded.insert(encoded.end(), bytes, bytes + length);
        return [encoded = std::move(encoded)]() mutable { return read_image({}, &encoded); };
    }
    return {};
}
}  // namespace retas::studio::media
