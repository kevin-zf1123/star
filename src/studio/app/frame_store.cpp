#include "frame_store.hpp"
#include "../paths.hpp"
#include "../render/ipc.hpp"
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#ifdef __APPLE__
#include <malloc/malloc.h>
#endif
#include <zlib.h>

namespace retas::studio {
namespace {
// Legacy entries store a dense image, with the high bit of the kind byte clear.
constexpr std::uint8_t sparse_flag = 0x80;
constexpr std::size_t stride = sizeof(PreviewPixel);
std::span<const std::uint8_t> raw(std::span<const PreviewPixel> pixels) {
    return {reinterpret_cast<const std::uint8_t*>(pixels.data()), pixels.size_bytes()};
}
void add_source(Writer& w, DrawingKey source, const std::map<DrawingId, ContentId>& sources, const ContentId& seed) {
    if (auto it = sources.find(source.id); it != sources.end() && !source.generation) {
        w.u8(1);
        w.raw(it->second);
    } else {
        w.u8(0);
        w.raw(seed);
        w.u64(source.id);
        w.u64(source.generation);
    }
}
fs::path path_for(const CachePolicy& policy, const FrameToken& key) {
    constexpr auto alphabet = "0123456789abcdef";
    std::string name;
    name.reserve(64);
    for (auto c : key.digest) {
        name += alphabet[c >> 4];
        name += alphabet[c & 15];
    }
    return policy.directory / "retas-studio-frames-v1" / name.substr(0, 2) / (name + ".z");
}
std::size_t pixel_count(const FrameToken& token) {
    if (token.width <= 0 || token.height <= 0 || std::uint64_t(token.width) * token.height > capacity::bytes / stride)
        throw std::length_error("Invalid cached image dimensions");
    return std::size_t(token.width) * token.height;
}
unsigned tier(const FrameToken& key) {
    return key.kind == FrameToken::Exposure ? 1 : 0;
}
}  // namespace

std::vector<PreviewPixel> FrameStore::Entry::unpack() const {
    return sparse ? sparse->expand() : pixels;
}
spiderui::Picture FrameStore::Entry::display(const FrameToken& key) const {
    if (picture || !sparse || key.kind != FrameToken::Exposure)
        return picture;
    std::lock_guard lock(display_mutex);
    if (auto saved = displayed.lock())
        return saved;
    auto out = std::make_shared<spiderui::Image>(key.width, key.height);
    out->color_space = 1;
    sparse->expand_into(out->rgba);
    displayed = out;
    return out;
}
std::size_t FrameStore::Entry::memory() const {
    return sizeof(Entry) + (sparse ? sparse->bytes() : pixels.capacity() * stride) +
           (picture ? picture->rgba.capacity() : 0);
}
fs::path FrameStore::default_directory() {
#ifdef _WIN32
    if (auto root = _wgetenv(L"LOCALAPPDATA"); root && *root)
        return fs::path(root) / "STAR" / "Cache";
#elif defined(__APPLE__)
    if (auto home = std::getenv("HOME"); home && *home)
        return fs::path(home) / "Library" / "Caches" / "STAR";
#else
    if (auto root = std::getenv("XDG_CACHE_HOME"); root && fs::path(root).is_absolute())
        return fs::path(root) / "STAR";
    if (auto home = std::getenv("HOME"); home && *home)
        return fs::path(home) / ".cache" / "STAR";
#endif
    return fs::temp_directory_path() / "STAR";
}
FrameStore::FrameStore(CachePolicy policy, std::function<void()> wake)
    : limits_(std::move(policy)), wake_(std::move(wake)) {
    if (limits_.disk && limits_.directory.empty()) {
        try {
            limits_.directory = default_directory();
        } catch (const fs::filesystem_error&) {
            limits_.disk = false;
        }
    }
    if (limits_.disk && !limits_.directory.is_absolute())
        throw std::invalid_argument("cache.directory_error");
    // Auto sizing leaves one share for foreground work. These budgets only
    // cover completed cache entries and can all be overridden independently.
    const auto [total, available] = physical_memory_status();
    const auto share = std::min(total, available) / 4;
    auto_ceiling_ = share;
    compact_exposures_ = !limits_.exposures;
    auto_film_ = !limits_.film;
    for (auto* n : {&limits_.film, &limits_.exposures, &limits_.thumbnails})
        if (!*n)
            *n = share;
    std::random_device random;
    for (auto& c : nonce_)
        c = std::uint8_t(random());
    reader_ = std::jthread([this](std::stop_token stop) { prefetch_loop(stop); });
}
FrameStore::~FrameStore() {
    {
        std::lock_guard lock(mutex_);
        reader_.request_stop();
    }
    work_.notify_all();
}
CachePolicy FrameStore::limits() const {
    std::lock_guard lock(mutex_);
    return limits_;
}
void FrameStore::working_set(const Project& p, bool full_previews) {
    // One process-wide budget follows the active paper. Leave an exact
    // drawing window in both directions and a second of playback at the
    // project frame rate. Explicit limits always take precedence.
    std::uint64_t largest{};
    for (const auto& d : p.drawings()) {
        const auto& b = d.document->data.base;
        largest = std::max(largest, std::uint64_t(b.width()) * b.height() * stride);
    }
    if (!largest)
        return;
    std::lock_guard lock(mutex_);
    auto cap = [&](std::uint64_t count) {
        const auto frame = largest + sizeof(Entry);
        return frame > auto_ceiling_ / count ? auto_ceiling_ : frame * count;
    };
    if (auto_film_)
        limits_.film = full_previews ? auto_ceiling_ : cap(1 + 2 * std::uint64_t(limits_.lookahead));
    if (compact_exposures_)
        limits_.exposures = cap(std::max<std::uint64_t>(p.sheet() ? p.sheet()->data().general.fps : 1,
                                                        std::uint64_t(limits_.lookahead) + 1));
    if (stats_.films > limits_.film || stats_.exposures > limits_.exposures) {
        reclaim_ = true;
        work_.notify_one();
    }
}
void FrameStore::release_unused() {
    std::lock_guard lock(mutex_);
    reclaim_ = true;
    work_.notify_one();
}
CacheStats FrameStore::stats() const {
    std::lock_guard lock(mutex_);
    auto s = stats_;
    s.queued = pending_.size() + film_pending_.size() + loading_.has_value();
    return s;
}
void FrameStore::error() {
    std::lock_guard lock(mutex_);
    ++stats_.errors;
}
void FrameStore::register_project(const Project& project) {
    std::map<DrawingId, ContentId> incoming;
    for (const auto& d : project.drawings()) {
        if (!d.source_id || d.document->state_generation() || d.document->modified())
            continue;
        auto path = d.document->path;
        if (project.packed()) {
            // Each open uses a new extraction root. Name a member by the
            // archive plus its relative path, keeping external references separate.
            const auto member = path.lexically_relative(project.root());
            if (!member.empty() && !member.is_absolute() && *member.begin() != "..")
                path = project.source_path() / member;
        }
        const auto name = utf8(path);
        Writer w;
        w.raw(*d.source_id);
        // The renderer now preserves nested groups and composes material
        // strokes with native colour lines. Old cached images for either
        // case can omit the correction paper or use the wrong group opacity.
        // Keep ordinary drawings warm across the change.
        const auto& data = d.document->data;
        if (!data.groups.empty() || std::ranges::any_of(data.layers, [](const Layer& layer) {
                return std::ranges::any_of(layer.planes, [](const Plane& plane) { return plane.ink && !plane.raster; });
            })) {
            w.u8(0);  // not a path character
            w.u8(1);
        }
        w.raw(ascii(name));
        incoming.emplace(d.id, content_id(w.data));
    }
    std::lock_guard lock(mutex_);
    if (!project.drawings().empty())
        managed_ = true;
    for (auto& d : project.drawings())
        live_[d.id] = d.document->state_generation();
    sources_.merge(incoming);
    prune();
}
bool FrameStore::current(const FrameToken& key) const {
    if (!managed_)
        return true;
    if (live_.empty())
        return false;
    return std::ranges::all_of(key.inputs, [&](auto d) {
        auto it = live_.find(d.id);
        return it != live_.end() && it->second == d.generation;
    });
}
void FrameStore::prune() {
    const auto stale = [&](const auto& key) { return !current(key); };
    for (auto it = memory_.begin(); it != memory_.end();) {
        if (!stale(it->first)) {
            ++it;
            continue;
        }
        const auto t = tier(it->first);
        lru_[t].erase(it->second.lru);
        (t ? stats_.exposures : stats_.films) -= it->second.value->memory();
        it = memory_.erase(it);
    }
    std::erase_if(spilling_, [&](const auto& entry) { return stale(entry.first); });
    std::erase_if(decoded_, [&](const auto& entry) { return stale(entry.first); });
    std::erase_if(display_window_, stale);
    std::erase_if(pending_, stale);
    std::erase_if(film_pending_, stale);
    if (loading_ && stale(*loading_))
        loading_.reset();
    if (wanted_ && stale(*wanted_))
        wanted_.reset();
    if (missed_ && stale(*missed_))
        missed_.reset();
    if (oversized_.second && stale(oversized_.first))
        oversized_ = {};
}
void FrameStore::forget_project(const Project& project) {
    std::lock_guard lock(mutex_);
    for (auto& d : project.drawings()) {
        live_.erase(d.id);
        sources_.erase(d.id);
    }
    prune();
}
void FrameStore::observe(DrawingKey key) {
    std::lock_guard lock(mutex_);
    auto [it, added] = live_.try_emplace(key.id, key.generation);
    if (!added && it->second != key.generation) {
        it->second = key.generation;
        prune();
    }
}
FrameToken FrameStore::token(const RenderKey& key) const {
    FrameToken id{key.motion_check ? FrameToken::MotionSource : FrameToken::Drawing, key.region.width,
                  key.region.height};
    Writer w;
    w.u8(id.kind);
    id.inputs.push_back(key.drawing);
    w.i32(key.region.x);
    w.i32(key.region.y);
    w.i32(id.width);
    w.i32(id.height);
    w.u8(key.minimum_width);
    w.u8(key.antialias);
    // Motion sources and their composites now resolve drawing-plane inks.
    // Retire both old disk keys, including the no-shadow variant.
    if (key.motion_check)
        w.u8(2);
    if (key.motion_check && key.motion_show_shadow)
        w.u8(1);
    {
        std::lock_guard lock(mutex_);
        add_source(w, key.drawing, sources_, nonce_);
    }
    id.digest = content_id(w.data);
    return id;
}
FrameToken FrameStore::exposure(std::span<const DrawingKey> layers, int width, int height, ThumbnailRequest limit,
                                std::span<const ExposureStyle> styles, std::span<const StageSample> samples) const {
    const auto size = ipc::reduced_size(width, height, limit);
    FrameToken id{FrameToken::Exposure, size[0], size[1]};
    Writer w;
    w.u8(id.kind);
    w.u8(samples.empty() ? (styles.empty() ? 4 : 5) : (styles.empty() ? 6 : 7));
    if (!samples.empty()) {
        if (samples.size() != layers.size())
            throw std::invalid_argument("Invalid exposure transforms");
        w.u32(std::uint32_t(samples.size()));
        for (auto& sample : samples) {
            for (auto x : sample.inverse)
                w.f64(x);
            w.f64(sample.opacity);
            for (auto n : sample.inset)
                w.i32(n);
            if (sample.inset[0] || sample.inset[1])
                for (auto n : sample.gate)
                    w.i32(n);
        }
    }
    if (!styles.empty()) {
        if (styles.size() != layers.size())
            throw std::invalid_argument("Track count differs from exposure layer count");
        w.u32(std::uint32_t(styles.size()));
        for (const auto& style : styles) {
            w.u8(style.bank == ScoreBank::Primary);
            w.u8(std::uint8_t(style.opacity));
            w.u8(std::uint8_t(style.mode));
            w.u32(style.tint);
        }
    }
    if (limit.transparent || limit.show_shadow)
        w.u8((limit.transparent ? 1 : 0) | (limit.show_shadow ? 2 : 0));
    id.inputs.assign(layers.begin(), layers.end());
    w.i32(width);
    w.i32(height);
    w.i32(id.width);
    w.i32(id.height);
    {
        std::lock_guard lock(mutex_);
        for (auto source : layers)
            add_source(w, source, sources_, nonce_);
    }
    id.digest = content_id(w.data);
    return id;
}
FrameStore::Value FrameStore::peek(const FrameToken& key, bool touch) {
    std::lock_guard lock(mutex_);
    if (!current(key))
        return {};
    if (auto it = memory_.find(key); it != memory_.end()) {
        if (touch) {
            auto& queue = lru_[tier(key)];
            queue.splice(queue.begin(), queue, it->second.lru);
            ++stats_.memory_hits;
        }
        return it->second.value;
    }
    if (auto it = spilling_.find(key); it != spilling_.end())
        return it->second;
    if (oversized_.second && oversized_.first == key)
        return oversized_.second;
    return {};
}
void FrameStore::insert(const FrameToken& key, Value value, bool backed) {
    const auto t = tier(key);
    std::unique_lock lock(mutex_);
    if (!current(key) || memory_.contains(key) || spilling_.contains(key))
        return;
    if (missed_ == key)
        missed_.reset();
    auto& queue = lru_[t];
    queue.push_front(key);
    try {
        memory_.emplace(key, Node{value, queue.begin(), backed});
    } catch (...) {
        queue.pop_front();
        throw;
    }
    (t ? stats_.exposures : stats_.films) += value->memory();
    // A prefetch hit may be an oversized display pin. Make the accounting
    // and the pin visible together before exposing that entry to playback.
    trim(t, lock);
}
void FrameStore::trim(unsigned t, std::unique_lock<std::mutex>& lock) {
    auto& queue = lru_[t];
    auto& usage = t ? stats_.exposures : stats_.films;
    const auto& limit = t ? limits_.exposures : limits_.film;
    while (usage > limit && !queue.empty()) {
        const auto key = queue.back();
        auto it = memory_.find(key);
        auto value = it->second.value;
        const bool publish = limits_.disk && !it->second.backed;
        if (wanted_ == key)
            oversized_ = {key, value};
        if (publish)
            spilling_.emplace(key, value);
        usage -= value->memory();
        memory_.erase(it);
        queue.pop_back();
        if (publish) {
            lock.unlock();
            bool ok = false;
            try {
                spill(key, *value);
                ok = true;
            } catch (const std::exception&) {
                error();
            }
            lock.lock();
            if (ok)
                ++stats_.writes;
            // A close and reopen may have reused the same persistent key.
            if (auto it = spilling_.find(key); it != spilling_.end() && it->second == value)
                spilling_.erase(it);
        }
    }
}
void FrameStore::spill(const FrameToken& key, const Entry& value) {
    const auto file = path_for(limits_, key);
    const auto pixels = pixel_count(key);
    Writer buffer;
    buffer.raw(key.digest);
    buffer.i32(key.width);
    buffer.i32(key.height);
    const auto kind = buffer.data.size();
    buffer.u8(key.kind);
    buffer.u8(value.background.has_value());
    const auto bg = value.background.value_or(PreviewPixel{});
    buffer.raw(raw({&bg, 1}));
    if (value.sparse && value.sparse->append_runs(buffer, pixels)) {
        buffer.data[kind] |= sparse_flag;
    } else {
        std::vector<PreviewPixel> expanded;
        std::span<const std::uint8_t> data;
        if (value.picture)
            data = value.picture->rgba;
        else if (value.sparse) {
            expanded = value.sparse->expand();
            data = raw(expanded);
        } else
            data = raw(value.pixels);
        if (data.size() != stride * pixels)
            throw std::length_error("cache.dimensions");
        buffer.raw(data);
    }
    uLongf count = compressBound(buffer.data.size());
    auto packed = std::make_unique_for_overwrite<std::uint8_t[]>(count);
    if (compress2(packed.get(), &count, buffer.data.data(), buffer.data.size(), Z_BEST_SPEED) != Z_OK)
        throw std::runtime_error("cache.compress");
    std::lock_guard file_guard(files_);
    fs::create_directories(file.parent_path());
    if (fs::is_symlink(file))
        throw std::runtime_error("cache.directory_error");
    write_file_atomic(file, {packed.get(), count});
}
FrameStore::Value FrameStore::restore(const FrameToken& key) {
    const auto file = path_for(limits_, key);
    constexpr std::size_t header = 32 + 8 + 2 + stride;
    uLongf expected = header + stride * pixel_count(key);
    Bytes compressed;
    {
        std::lock_guard file_guard(files_);
        auto info = fs::symlink_status(file);
        if (!fs::is_regular_file(info))
            return {};
        auto n = fs::file_size(file);
        if (!n || n > compressBound(expected))
            return {};
        std::ifstream src(file, std::ios::binary);
        compressed.resize(n);
        if (!src.read(reinterpret_cast<char*>(compressed.data()), std::streamsize(n)) || src.peek() != EOF)
            return {};
    }
    // A sparse hit touches only its actual payload. Keep the dense extent as
    // the upper bound on decompression, including older cache directories.
    auto data = std::make_unique_for_overwrite<std::uint8_t[]>(expected);
    uLongf decoded = expected;
    if (uncompress(data.get(), &decoded, compressed.data(), compressed.size()) != Z_OK || decoded < header)
        return {};
    Reader reader({data.get(), decoded});
    if (!std::ranges::equal(reader.take(key.digest.size()), key.digest) || reader.i32() != key.width ||
        reader.i32() != key.height)
        return {};
    const auto kind = reader.u8();
    const auto has_bg = reader.u8();
    if ((kind & ~sparse_flag) != key.kind || has_bg > 1)
        return {};
    auto value = std::make_shared<Entry>();
    auto bg = reader.take(stride);
    if (has_bg)
        value->background = PreviewPixel{bg[0], bg[1], bg[2], bg[3]};
    if (kind & sparse_flag) {
        value->sparse = SparsePreview::read_runs(reader, pixel_count(key));
        return value;
    }
    if (decoded != expected)
        return {};
    const auto pixels = reader.take(reader.remaining());
    if (key.kind == FrameToken::Exposure) {
        if (compact_exposures_) {
            value->sparse = SparsePreview::pack(pixels, PreviewPixel{255, 255, 255, 255});
            if (value->sparse)
                return value;
        }
        auto pic = std::make_shared<spiderui::Image>(key.width, key.height);
        pic->color_space = 1;
        std::ranges::copy(pixels, pic->rgba.begin());
        value->picture = std::move(pic);
    } else {
        value->sparse = SparsePreview::pack(pixels);
        if (!value->sparse) {
            value->pixels.resize(pixel_count(key));
            std::memcpy(value->pixels.data(), pixels.data(), pixels.size());
        }
    }
    return value;
}
FrameStore::Value FrameStore::fetch(const FrameToken& key) {
    if (auto value = peek(key))
        return value;
    {
        std::lock_guard lock(mutex_);
        if (!limits_.disk || !current(key))
            return {};
    }
    try {
        if (auto value = restore(key)) {
            {
                std::lock_guard lock(mutex_);
                if (!current(key))
                    return {};
                ++stats_.disk_hits;
            }
            insert(key, value, true);
            return value;
        }
    } catch (const std::exception&) {
        error();
    }
    return {};
}
bool FrameStore::read(Result& result) {
    auto value = fetch(token(result.key));
    if (!value)
        return false;
    auto pixels = value->unpack();
    result.background = value->background;
    if (auto options = result.key.thumbnail)
        result.thumbnail =
            ipc::reduce(raw(pixels), result.key.region.width, result.key.region.height, result.background, *options);
    if (!result.key.thumbnail || !result.key.thumbnail->only)
        result.pixels = std::move(pixels);
    return true;
}
bool FrameStore::resident(Result& result) {
    auto value = peek(token(result.key));
    if (!value)
        return false;
    result.pixels = value->unpack();
    result.background = value->background;
    return true;
}
void FrameStore::retain(Result& rendered) {
    if (!rendered.error.empty() || rendered.pixels.empty())
        return;
    try {
        auto value = std::make_shared<Entry>();
        value->background = rendered.background;
        if (rendered.sparse)
            value->sparse = std::move(rendered.sparse);
        else {
            // Flattened references often have opaque paper. Preserve all four
            // channels of every exception to the selected background.
            const auto& samples = rendered.pixels;
            const auto fill = samples.front() == samples.back() ? samples.front() : PreviewPixel{};
            value->sparse = SparsePreview::pack(raw(samples), fill);
        }
        rendered.sparse.reset();
        if (!value->sparse) {
            if (rendered.key.thumbnail && rendered.key.thumbnail->only)
                value->pixels = std::move(rendered.pixels);
            else
                value->pixels = rendered.pixels;
        }
        insert(token(rendered.key), std::move(value), false);
    } catch (const std::exception&) {
        error();
    }
}
bool FrameStore::contains(const FrameToken& key) {
    return bool(peek(key, false));
}
spiderui::Picture FrameStore::picture(const FrameToken& key) {
    auto value = peek(key);
    return value ? value->display(key) : nullptr;
}
spiderui::Picture FrameStore::load_picture(const FrameToken& key) {
    auto value = fetch(key);
    return value ? value->display(key) : nullptr;
}
void FrameStore::publish(const FrameToken& key, spiderui::Picture image) {
    if (!image || key.kind != FrameToken::Exposure || image->width != unsigned(key.width) ||
        image->height != unsigned(key.height))
        throw std::invalid_argument("cache.dimensions");
    auto e = std::make_shared<Entry>();
    if (compact_exposures_)
        e->sparse = SparsePreview::pack(image->rgba, PreviewPixel{255, 255, 255, image->rgba[3]});
    if (!e->sparse)
        e->picture = std::move(image);
    insert(key, std::move(e), false);
}
void FrameStore::prefetch_film(std::span<const FrameToken> keys) {
    std::lock_guard lock(mutex_);
    film_pending_.clear();
    for (const auto& key : keys)
        if (!memory_.contains(key) && !spilling_.contains(key) && loading_ != key)
            film_pending_.push_back(key);
    work_.notify_one();
}
void FrameStore::prefetch(std::span<const FrameToken> list) {
    std::lock_guard lock(mutex_);
    pending_.clear();
    display_window_.clear();
    // Keep decode-ahead bounded even when hundreds of holds share a cache.
    // These are presentation pins, independent of the sparse/disk LRU.
    std::uint64_t room = std::min<std::uint64_t>(limits_.exposures / 4, 64ull << 20);
    if (compact_exposures_)
        for (const auto& key : list) {
            if (key.kind != FrameToken::Exposure || display_window_.contains(key))
                continue;
            auto size = pixel_count(key) * stride;
            if (size > room)
                break;
            room -= size;
            display_window_.insert(key);
        }
    std::erase_if(decoded_, [&](const auto& entry) { return !display_window_.contains(entry.first); });
    if (list.empty()) {
        wanted_.reset();
        oversized_ = {};
        return;
    }
    wanted_ = list.front();
    if (oversized_.first != *wanted_)
        oversized_ = {};
    std::uint64_t bytes{};
    for (auto& key : list) {
        bytes += sizeof(Entry) + stride * pixel_count(key);
        if (key != *wanted_ && bytes > limits_.exposures)
            break;
        if (auto it = memory_.find(key); it != memory_.end()) {
            auto& lru = lru_[tier(key)];
            lru.splice(lru.begin(), lru, it->second.lru);
            if (display_window_.contains(key) && it->second.value->sparse && !decoded_.contains(key) &&
                loading_ != key && std::ranges::find(pending_, key) == pending_.end())
                pending_.push_back(key);
            continue;
        }
        if (auto it = spilling_.find(key); it != spilling_.end()) {
            if (key == *wanted_)
                oversized_ = {key, it->second};
            continue;
        }
        if ((oversized_.second && oversized_.first == key) || missed_ == key || loading_ == key)
            continue;
        pending_.push_back(key);
    }
    work_.notify_one();
}
bool FrameStore::missed(const FrameToken& key) const {
    std::lock_guard lock(mutex_);
    return missed_ == key;
}
void FrameStore::prefetch_loop(std::stop_token stop) {
    while (!stop.stop_requested()) {
        std::unique_lock lock(mutex_);
        work_.wait(lock,
                   [&] { return stop.stop_requested() || reclaim_ || !pending_.empty() || !film_pending_.empty(); });
        if (stop.stop_requested())
            return;
        if (reclaim_ && pending_.empty() && film_pending_.empty()) {
            reclaim_ = false;
            trim(0, lock);
            trim(1, lock);
            lock.unlock();
#ifdef __APPLE__
            malloc_zone_pressure_relief(nullptr, 0);
#endif
            continue;
        }
        auto& queue = pending_.empty() ? film_pending_ : pending_;
        const auto key = queue.front();
        queue.pop_front();
        loading_ = key;
        const bool present = display_window_.contains(key);
        lock.unlock();
        Value value;
        spiderui::Picture prepared;
        try {
            value = fetch(key);
            if (present && value && value->sparse)
                prepared = value->display(key);
        } catch (const std::exception&) {
            error();
        }
        lock.lock();
        loading_.reset();
        if (prepared && display_window_.contains(key) && current(key))
            decoded_.insert_or_assign(key, std::move(prepared));
        bool notify = wanted_ == key || key.kind != FrameToken::Exposure;
        if (wanted_ == key && current(key)) {
            if (value) {
                missed_.reset();
                if (!memory_.contains(key))
                    oversized_ = {key, std::move(value)};
            } else if (!memory_.contains(key) && !spilling_.contains(key) &&
                       !(oversized_.second && oversized_.first == key))
                missed_ = key;
        }
        lock.unlock();
        if (notify && wake_)
            wake_();
    }
}
}  // namespace retas::studio
