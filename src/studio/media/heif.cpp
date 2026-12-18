#include "image.hpp"
#include "isom.hpp"
#include "yuv.hpp"
#include <ihevc_typedefs.h>
#include <ihevcd_cxa.h>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <stdexcept>

namespace retas::studio::media {
namespace {
using iso::Box;
using iso::File;
using iso::Range;
using iso::require;
using iso::supported;

struct Location {
    std::vector<Range> spans;
    std::vector<Box> properties;
    std::vector<unsigned> children;
    std::string type;
};
struct Container {
    File input;
    std::map<unsigned, Location> items;
    unsigned primary{};
    explicit Container(const fs::path& file) : input(file) {
        const auto meta = input.find(input.all(), "meta").skip(4);
        auto id = input.read(input.find(meta, "pitm"));
        Reader p(id);
        const auto version = p.u8();
        p.take(3);
        primary = version ? p.u32() : p.u16();
        auto info = input.find(meta, "iinf");
        auto header = input.read(info.slice(0, 4));
        auto children = info.skip(header.front() ? 8 : 6);
        while (children.size) {
            auto entry = input.next(children);
            if (entry.type != "infe")
                continue;
            auto bytes = input.read(entry);
            Reader r(bytes);
            auto v = r.u8();
            if (v != 2 && v != 3)
                continue;
            r.take(3);
            auto code = v == 2 ? std::uint32_t(r.u16()) : r.u32();
            if (r.u16())
                continue; // protected content is unavailable
            auto type = r.take(4);
            items[code].type = std::string(type.begin(), type.end());
        }
        auto props = input.find(meta, "iprp");
        auto list = Range(input.find(props, "ipco"));
        std::vector<Box> properties;
        while (list.size)
            properties.push_back(input.next(list));
        auto map = input.read(input.find(props, "ipma"));
        Reader m(map);
        auto ver = m.u8();
        auto extended = m.integer(3) & 1;
        auto count = m.u32();
        for (unsigned i = 0; i < count; ++i) {
            auto code = ver ? m.u32() : m.u16();
            auto& out = items[code].properties;
            for (int k = m.u8(); k > 0; --k) {
                unsigned ix = extended ? m.u16() & 0x7fff : m.u8() & 127;
                if (!ix)
                    continue;
                require(ix <= properties.size());
                out.push_back(properties[ix - 1]);
            }
        }
        auto idat = input.find(meta, "idat", false);
        auto directory = input.read(input.find(meta, "iloc"));
        Reader d(directory);
        const auto v = d.u8();
        supported(v <= 2);
        d.take(3);
        auto a = d.u8(), b = d.u8();
        const unsigned offset = a >> 4, length = a & 15, base = b >> 4, index = v ? b & 15 : 0;
        require(offset <= 8 && length <= 8 && base <= 8 && index <= 8);
        auto n = v == 2 ? d.u32() : d.u16();
        for (unsigned i = 0; i < n; ++i) {
            auto code = v == 2 ? d.u32() : d.u16();
            auto method = v ? d.u16() & 15 : 0;
            const auto external = d.u16();
            auto start = d.integer(base);
            auto& chunks = items[code].spans;
            for (int j = d.u16(); j > 0; --j) {
                d.take(index);
                auto pos = d.integer(offset), size = d.integer(length);
                if (method > 1 || external)
                    continue;
                Range source = method ? Range(idat) : input.all();
                require(size > 0);
                chunks.push_back(source.skip(start).slice(pos, size));
            }
        }
        if (auto links = input.find(meta, "iref", false); links.size) {
            auto big = input.read(links.slice(0, 1)).front() != 0;
            auto refs = links.skip(4);
            while (refs.size) {
                auto entry = input.next(refs);
                if (entry.type != "dimg")
                    continue;
                auto raw = input.read(entry);
                Reader r(raw);
                auto code = big ? r.u32() : r.u16();
                auto& targets = items[code].children;
                for (int i = r.u16(); i > 0; --i)
                    targets.push_back(big ? r.u32() : r.u16());
            }
        }
    }
    Bytes bytes(const Location& item) {
        Bytes out;
        for (auto s : item.spans) {
            require(s.size <= input.all().size - out.size());
            auto part = input.read(s);
            out.insert(out.end(), part.begin(), part.end());
        }
        supported(!out.empty());
        return out;
    }
};
struct Delete {
    void operator()(iv_obj_t* handle) const {
        ivd_delete_ip_t in{};
        ivd_delete_op_t out{};
        in.u4_size = sizeof(in);
        in.e_cmd = IVD_CMD_DELETE;
        out.u4_size = sizeof(out);
        ihevcd_cxa_api_function(handle, &in, &out);
    }
};
void* allocate(void*, WORD32 align, WORD32 size) {
    void* ptr{};
    if (size <= 0 || align <= 0)
        return nullptr;
    if (posix_memalign(&ptr, std::max<std::size_t>(std::size_t(align), sizeof(void*)), std::size_t(size)))
        return nullptr;
    return ptr;
}
class Hevc {
    std::unique_ptr<iv_obj_t, Delete> handle;
    std::array<Bytes, 3> buffers;

public:
    Hevc() {
        ihevcd_cxa_create_ip_t input{};
        ihevcd_cxa_create_op_t output{};
        auto& in = input.s_ivd_create_ip_t;
        auto& out = output.s_ivd_create_op_t;
        in.u4_size = sizeof(input);
        out.u4_size = sizeof(output);
        in.e_cmd = IVD_CMD_CREATE;
        in.e_output_format = IV_YUV_420P;
        in.pf_aligned_alloc = allocate;
        in.pf_aligned_free = [](void*, void* p) { std::free(p); };
        auto result = ihevcd_cxa_api_function(nullptr, &input, &output);
        supported(result == IV_SUCCESS && out.pv_handle);
        handle.reset(static_cast<iv_obj_t*>(out.pv_handle));
        handle->u4_size = sizeof(iv_obj_t);
        handle->pv_fxns = reinterpret_cast<void*>(&ihevcd_cxa_api_function);
    }
    void mode(IVD_VIDEO_DECODE_MODE_T m) {
        ivd_ctl_set_config_ip_t in{};
        ivd_ctl_set_config_op_t out{};
        in.u4_size = sizeof(in);
        in.e_cmd = IVD_CMD_VIDEO_CTL;
        in.e_sub_cmd = IVD_CMD_CTL_SETPARAMS;
        in.e_frm_skip_mode = IVD_SKIP_NONE;
        in.e_frm_out_mode = IVD_DISPLAY_FRAME_OUT;
        in.e_vid_dec_mode = m;
        out.u4_size = sizeof(out);
        supported(ihevcd_cxa_api_function(handle.get(), &in, &out) == IV_SUCCESS);
    }
    ivd_video_decode_op_t feed(std::span<UWORD8> bytes, bool header) {
        ihevcd_cxa_video_decode_ip_t input{};
        ihevcd_cxa_video_decode_op_t output{};
        auto& in = input.s_ivd_video_decode_ip_t;
        auto& out = output.s_ivd_video_decode_op_t;
        in.u4_size = sizeof(input);
        in.e_cmd = IVD_CMD_VIDEO_DECODE;
        out.u4_size = sizeof(output);
        require(bytes.size() <= std::numeric_limits<WORD32>::max());
        in.pv_stream_buffer = bytes.data();
        in.u4_num_Bytes = UWORD32(bytes.size());
        if (!header) {
            auto& dest = in.s_out_buffer;
            dest.u4_num_bufs = 3;
            for (int i = 0; i < 3; ++i) {
                dest.pu1_bufs[i] = buffers[i].data();
                dest.u4_min_out_buf_size[i] = UWORD32(buffers[i].size());
            }
        }
        auto result = ihevcd_cxa_api_function(handle.get(), &input, &output);
        supported(result == IV_SUCCESS || out.u4_output_present);
        require(out.u4_num_bytes_consumed <= bytes.size());
        return out;
    }
    spiderui::Picture picture(Bytes& input, iso::Track track) {
        mode(IVD_DECODE_HEADER);
        auto header = feed(input, true);
        supported(header.u4_pic_wd && header.u4_pic_ht && header.u4_num_bytes_consumed > 0);
        ivd_ctl_getbufinfo_ip_t in{};
        ivd_ctl_getbufinfo_op_t out{};
        in.u4_size = sizeof(in);
        in.e_cmd = IVD_CMD_VIDEO_CTL;
        in.e_sub_cmd = IVD_CMD_CTL_GETBUFINFO;
        out.u4_size = sizeof(out);
        supported(ihevcd_cxa_api_function(handle.get(), &in, &out) == IV_SUCCESS && out.u4_min_num_out_bufs == 3);
        for (int i = 0; i < 3; ++i) {
            require(out.u4_min_out_buf_size[i] > 0);
            buffers[i].resize(out.u4_min_out_buf_size[i]);
        }
        mode(IVD_DECODE_FRAME);
        auto data = std::span{input}.subspan(header.u4_num_bytes_consumed);
        auto result = feed(data, false);
        if (!result.u4_output_present) {
            ivd_ctl_flush_ip_t flush{};
            ivd_ctl_flush_op_t flushed{};
            flush.u4_size = sizeof(flush);
            flushed.u4_size = sizeof(flushed);
            flush.e_cmd = IVD_CMD_VIDEO_CTL;
            flush.e_sub_cmd = IVD_CMD_CTL_FLUSH;
            supported(ihevcd_cxa_api_function(handle.get(), &flush, &flushed) == IV_SUCCESS);
            result = feed({}, false);
        }
        supported(result.u4_output_present);
        auto& frame = result.s_disp_frm_buf;
        supported(frame.u4_y_wd && frame.u4_y_ht && frame.u4_y_strd >= frame.u4_y_wd &&
                  frame.u4_u_strd >= (frame.u4_y_wd + 1) / 2 && frame.u4_u_strd == frame.u4_v_strd &&
                  frame.u4_bit_depth <= 8);
        const UWORD8* plane[] = {static_cast<UWORD8*>(frame.pv_y_buf),
                                 static_cast<UWORD8*>(frame.pv_u_buf),
                                 static_cast<UWORD8*>(frame.pv_v_buf)};
        for (int i = 0; i < 3; ++i) {
            const auto w = i ? (frame.u4_y_wd + 1) / 2 : frame.u4_y_wd,
                       h = i ? (frame.u4_y_ht + 1) / 2 : frame.u4_y_ht;
            auto stride = i ? frame.u4_u_strd : frame.u4_y_strd;
            auto delta = std::uintptr_t(plane[i]) - std::uintptr_t(buffers[i].data());
            require(delta < buffers[i].size() && std::uint64_t(h - 1) * stride + w <= buffers[i].size() - delta);
        }
        track.width = frame.u4_y_wd;
        track.height = frame.u4_y_ht;
        ihevcd_cxa_ctl_get_vui_params_ip_t params{};
        ihevcd_cxa_ctl_get_vui_params_op_t vui{};
        params.u4_size = sizeof(params);
        params.e_cmd = IVD_CMD_VIDEO_CTL;
        params.e_sub_cmd = IVD_CONTROL_API_COMMAND_TYPE_T(IHEVCD_CXA_CMD_CTL_GET_VUI_PARAMS);
        vui.u4_size = sizeof(vui);
        if (ihevcd_cxa_api_function(handle.get(), &params, &vui) == IV_SUCCESS) {
            track.full_range = vui.u1_video_full_range_flag;
            if (vui.u1_colour_description_present_flag)
                track.matrix = vui.u1_matrix_coefficients;
        }
        return iso::yuv420(track, plane, int(frame.u4_y_strd), int(frame.u4_u_strd));
    }
};
spiderui::Picture decode_item(Container& file, const Location& item) {
    supported(item.type == "hvc1" || item.type == "hev1");
    iso::Track track;
    for (auto& property : item.properties) {
        if (property.type == "hvcC") {
            auto config = file.input.read(property);
            Reader r(config);
            supported(r.u8() == 1);
            r.take(20);
            track.length_size = (r.u8() & 3) + 1;
            for (int j = r.u8(); j > 0; --j) {
                r.u8();
                for (int count = r.u16(); count > 0; --count) {
                    auto part = r.take(r.u16());
                    track.config.insert(track.config.end(), {0, 0, 0, 1});
                    track.config.insert(track.config.end(), part.begin(), part.end());
                }
            }
        } else if (property.type == "colr") {
            auto bytes = file.input.read(property);
            Reader r(bytes);
            if (r.u32() != 0x6e636c78)
                continue;
            r.take(4);
            track.matrix = r.u16();
            track.full_range = r.u8() & 128;
        }
    }
    supported(track.length_size && !track.config.empty());
    Bytes stream = std::move(track.config);
    iso::annex_b(stream, file.bytes(item), track.length_size);
    return Hevc{}.picture(stream, std::move(track));
}
spiderui::Picture mosaic(Container& file, const Location& item) {
    auto bytes = file.bytes(item);
    Reader r(bytes);
    supported(!r.u8());
    auto length = (r.u8() & 1) ? 4 : 2;
    unsigned rows = r.u8() + 1, cols = r.u8() + 1;
    auto w = unsigned(r.integer(length)), h = unsigned(r.integer(length));
    require(rows * cols == item.children.size() && w && h);
    std::shared_ptr<spiderui::Image> out;
    unsigned tile_width = 0, tile_height = 0;
    for (unsigned i = 0; i < rows * cols; ++i) {
        auto tile = decode_item(file, file.items.at(item.children[i]));
        if (!out) {
            tile_width = tile->width;
            tile_height = tile->height;
            require(tile_width && tile_height && cols == 1 + (w - 1) / tile_width &&
                    rows == 1 + (h - 1) / tile_height);
            out = std::make_shared<spiderui::Image>(w, h);
            out->color_space = 1;
        }
        require(tile->width == tile_width && tile->height == tile_height);
        auto x = (i % cols) * tile_width, y = (i / cols) * tile_height;
        for (unsigned j = 0; j < std::min(tile_height, h - y); ++j) {
            auto* dst = out->rgba.data() + (std::size_t(y + j) * w + x) * 4;
            std::copy_n(tile->rgba.data() + std::size_t(j) * tile_width * 4,
                        std::size_t(std::min(tile_width, w - x)) * 4,
                        dst);
        }
    }
    return out;
}
spiderui::Picture orient(Container& c, const Location& record, spiderui::Picture frame) {
    for (auto& prop : record.properties) {
        if (prop.type != "irot" && prop.type != "imir" && prop.type != "clap")
            continue;
        auto data = c.input.read(prop);
        Reader r(data);
        unsigned w = frame->width, h = frame->height, l = 0, t = 0;
        unsigned degrees = 0;
        bool mx = false, my = false;
        if (prop.type == "irot")
            degrees = (r.u8() & 3) * 90; // counterclockwise
        else if (prop.type == "imir") {
            my = (r.u8() & 1) != 0;
            mx = !my;
        } else {
            auto fraction = [&](bool signed_value) {
                const auto n = r.u32(), d = r.u32();
                require(d);
                return (signed_value ? double(std::bit_cast<std::int32_t>(n)) : double(n)) / d;
            };
            auto width = fraction(false), height = fraction(false);
            auto x = (w - width) / 2 + fraction(true), y = (h - height) / 2 + fraction(true);
            supported(width >= 1 && height >= 1 && x >= 0 && y >= 0 && x + width <= w && y + height <= h);
            w = unsigned(std::round(width));
            h = unsigned(std::round(height));
            l = unsigned(std::round(x));
            t = unsigned(std::round(y));
            require(std::uint64_t(l) + w <= frame->width && std::uint64_t(t) + h <= frame->height);
        }
        bool swap = degrees == 90 || degrees == 270;
        auto out = std::make_shared<spiderui::Image>(swap ? h : w, swap ? w : h);
        out->color_space = 1;
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x) {
                unsigned dx = mx ? w - 1 - x : x, dy = my ? h - 1 - y : y;
                if (degrees == 90) {
                    dx = y;
                    dy = w - 1 - x;
                } else if (degrees == 180) {
                    dx = w - 1 - x;
                    dy = h - 1 - y;
                } else if (degrees == 270) {
                    dx = h - 1 - y;
                    dy = x;
                }
                auto* src = frame->rgba.data() + 4 * (std::size_t(y + t) * frame->width + (x + l));
                std::copy_n(src, 4, out->rgba.data() + 4 * (std::size_t(dy) * out->width + dx));
            }
        frame = std::move(out);
    }
    return frame;
}
} // namespace
spiderui::Picture read_heif(const fs::path& path) {
    try {
        Container container(path);
        auto& item = container.items.at(container.primary);
        auto frame = item.type == "grid" ? mosaic(container, item) : decode_item(container, item);
        return orient(container, item, std::move(frame));
    } catch (const std::exception&) {
        throw std::runtime_error("reference.invalid");
    }
}
} // namespace retas::studio::media
