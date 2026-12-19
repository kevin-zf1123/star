#include "ipc.hpp"
#include "../../io/cel/render_input.hpp"
#include <algorithm>
#include <thread>
#include <exception>
#include <mutex>

namespace retas::studio::ipc {
void process(std::span<std::uint8_t> mapping) {
    if (mapping.size() < sizeof(Header))
        throw std::invalid_argument("Truncated render memory");
    Header h;
    std::memcpy(&h, mapping.data(), sizeof(h));
    if (mapping.size() != bytes(h) || h.status != Status::Waiting || !h.input_size)
        throw std::invalid_argument("Invalid render memory");
    try {
        auto doc = decode_render_input(mapping.subspan(sizeof(h), h.input_size));
        if (std::int64_t(h.x) + h.width > doc.base.width() || std::int64_t(h.y) + h.height > doc.base.height())
            throw std::invalid_argument("Render region outside drawing");
        PreviewOptions options;
        options.motion_check = h.motion_check != Editing;
        options.stylos_score_pixels = options.motion_check;
        options.motion_show_shadow = h.motion_check == MotionWithShadow;
        options.minimum_line_width = h.minimum_width;
        options.drawing_vector_antialias = h.antialias;
        options.drawing_plane_inks = true;
        const PreviewScene scene(doc, nullptr, {}, options);
        if (auto bg = scene.background()) {
            h.has_background = 1;
            h.background = *bg;
        }
        auto output = mapping.subspan(sizeof(h) + h.input_size);
        const unsigned hardware = std::max(1u, std::thread::hardware_concurrency());
        const unsigned count = std::min({unsigned(h.height), hardware, h.threads ? h.threads : hardware});
        std::exception_ptr failure;
        std::mutex mutex;
        auto band = [&](unsigned index) {
            try {
                int first = int(std::int64_t(h.height) * index / count);
                int end = int(std::int64_t(h.height) * (index + 1) / count);
                auto image = scene.render_layers({h.x, h.y + first, h.width, end - first});
                const auto n = std::size_t(end - first) * h.width;
                if (image.pixels().size() != n)
                    throw std::runtime_error("Unexpected renderer output extent");
                std::memcpy(output.data() + std::size_t(first) * h.width * sizeof(PreviewPixel),
                            image.pixels().data(),
                            n * sizeof(PreviewPixel));
            } catch (...) {
                std::lock_guard lock(mutex);
                if (!failure)
                    failure = std::current_exception();
            }
        };
        {
            std::vector<std::jthread> workers;
            for (unsigned i = 1; i < count; ++i)
                workers.emplace_back(band, i);
            band(0);
        }
        if (failure)
            std::rethrow_exception(failure);
        h.status = Status::Complete;
    } catch (const std::exception& e) {
        auto error = std::string_view(e.what());
        h.message_size = std::min(mapping.size() - sizeof(Header), error.size());
        std::memcpy(mapping.data() + sizeof(Header), error.data(), h.message_size);
        h.status = Status::Failed;
    }
    std::memcpy(mapping.data(), &h, sizeof(h));
}
} // namespace retas::studio::ipc
