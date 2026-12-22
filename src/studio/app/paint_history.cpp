#include "app.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using Block = std::shared_ptr<const TilePatch>;
using Blocks = std::vector<Block>;

bool encloses(Rect r, Rect other) {
    return other.x >= r.x && other.y >= r.y && other.x + other.width <= r.x + r.width &&
           other.y + other.height <= r.y + r.height;
}
void add(Blocks& list, const Block& block) {
    std::erase_if(list, [&](const Block& item) { return encloses(block->area, item->area); });
    list.push_back(block);
}
// Read the visible drawing without the paper, onion skin or movie. A second
// stroke may already be down while the first full-size render is still pending.
Block capture(Rect area, const Cached& base, const Blocks& pending) {
    auto copy = std::make_shared<TilePatch>();
    copy->area = area;
    copy->pixels.resize(std::size_t(area.width) * area.height);
    auto paste = [&](Rect src, const auto& pixels) {
        const int x = std::max(area.x, src.x), right = std::min(area.x + area.width, src.x + src.width);
        if (x >= right)
            return;
        const int end = std::min(area.y + area.height, src.y + src.height);
        for (int y = std::max(area.y, src.y); y < end; ++y)
            std::copy_n(pixels.data() + std::size_t(y - src.y) * src.width + x - src.x, right - x,
                        copy->pixels.data() + std::size_t(y - area.y) * area.width + x - area.x);
    };
    paste({0, 0, int(base.picture->width), int(base.picture->height)}, base.pixels);
    for (auto& block : pending)
        paste(block->area, block->pixels);
    return copy;
}
struct Edit {
    Blocks undo, redo;
    std::size_t bytes{};
};
}  // namespace

// A window-thread-only image cache. Document owns all history and validates
// the edit before these pixels can be used. A cache miss only costs a redraw.
struct PaintHistory {
    std::weak_ptr<Document> document;
    DrawingKey current, base;
    std::deque<Edit> edits;
    std::size_t cursor{}, bytes{}, limit{};
    Blocks pending;
    bool antialias{};
    std::size_t pending_size() const {
        // Charge pending blocks even if they also appear in the history
        // ring. A branch can drop a redo record while retaining its pixels.
        std::size_t n{};
        for (auto& p : pending)
            n += sizeof(TilePatch) + sizeof(Block) + p->pixels.size() * sizeof(PreviewPixel);
        return n;
    }
    bool matches(const App& app, DrawingKey before) const {
        return before == current && document.lock() == app.project.active().document &&
               antialias == app.preferences_.canvas_antialias;
    }
    bool ready(const Cached& c, DrawingKey before) {
        if (!c.picture || !c.error.empty() || c.pixels.size() != std::size_t(c.picture->width) * c.picture->height)
            return false;
        if (c.key == before) {
            base = before;
            pending.clear();
            return true;
        }
        return c.updated_key == before && base == c.key && !pending.empty();
    }
    bool record(const App& app, DrawingKey before, const Cached& c, const Patch& update) {
        const auto& doc = app.project.active().document;
        const auto after = app.project.key(before.id);
        if (after.generation != before.generation + 1 || !doc->can_undo() || !ready(c, before) ||
            doc->data.base.width() != int(c.picture->width) || doc->data.base.height() != int(c.picture->height))
            return false;
        const auto budget = app.opts.cache_bytes.value_or(app.frames ? app.frames->limits().film : 0);
        limit = std::min<std::uint64_t>(32u << 20, budget / 8);
        Edit edit;
        auto admit = [&](Rect area, std::size_t count) {
            if (area.x < 0 || area.y < 0 || area.width < 1 || area.height < 1 ||
                std::uint64_t(area.x) + area.width > c.picture->width ||
                std::uint64_t(area.y) + area.height > c.picture->height ||
                std::size_t(area.width) * area.height != count)
                return false;
            edit.bytes += 2 * (count * sizeof(PreviewPixel) + sizeof(TilePatch) + sizeof(Block));
            return edit.bytes <= limit;
        };
        if (update.tiles.empty()) {
            if (!admit(update.area, update.pixels.size()))
                return false;
            edit.redo.push_back(std::make_shared<TilePatch>(TilePatch{update.area, update.pixels}));
        } else {
            for (auto& [_, block] : update.tiles) {
                if (!block || !admit(block->area, block->pixels.size()))
                    return false;
                edit.redo.push_back(block);
            }
        }
        for (auto& block : edit.redo)
            edit.undo.push_back(capture(block->area, c, pending));
        for (auto& block : edit.redo)
            add(pending, block);
        while (edits.size() > cursor) {
            bytes -= edits.back().bytes;
            edits.pop_back();
        }
        // Never outgrow the active window's share of the preview budget,
        // including when the pen outruns the background renderer.
        auto live = pending_size();
        if (live + edit.bytes > limit || pending.size() > 2048)
            return false;
        while (!edits.empty() && (bytes + edit.bytes + live > limit || edits.size() >= 64)) {
            bytes -= edits.front().bytes;
            edits.pop_front();
        }
        bytes += edit.bytes;
        edits.push_back(std::move(edit));
        cursor = edits.size();
        document = doc;
        current = after;
        antialias = app.preferences_.canvas_antialias;
        return true;
    }
    bool step(App& app, DrawingKey before, Cached& c, bool redo) {
        const auto after = app.project.key(before.id);
        if (!matches(app, before) || after.generation != before.generation + 1 ||
            (redo ? cursor == edits.size() : cursor == 0) || !ready(c, before))
            return false;
        const auto& blocks = redo ? edits[cursor++].redo : edits[--cursor].undo;
        for (const auto& block : blocks)
            add(pending, block);
        if (bytes + pending_size() > limit || pending.size() > 2048)
            return false;
        current = after;
        return true;
    }
};
std::uint64_t App::paint_history_bytes() const {
    return paint_history ? paint_history->bytes + paint_history->pending_size() : 0;
}
void App::record_paint(DrawingKey before, const Cached& c, const Patch* update) {
    if (!update || (preferences_.canvas_antialias && !preferences_.live_antialias)) {
        paint_history.reset();
        return;
    }
    try {
        if (!paint_history || !paint_history->matches(*this, before))
            paint_history = std::make_shared<PaintHistory>();
        if (!paint_history->record(*this, before, c, *update))
            paint_history.reset();
    } catch (const std::bad_alloc&) {
        paint_history.reset();
    }
}
void App::preview_paint_history(Cached& c, std::span<const ReferenceView> refs) {
    if (!paint_history || paint_history->pending.empty() ||
        !paint_history->matches(*this, project.key(project.active_id())) || c.key != paint_history->base)
        return;
    std::vector<RenderedArea> views;
    views.reserve(paint_history->pending.size());
    for (const auto& tile : paint_history->pending) {
        const auto area = tile->area;
        auto pixels = tile->pixels;
        layer_references(pixels, area, refs);
        apply_media(pixels, area);
        views.push_back({area, picture(pixels, area.width, area.height, c.background, area.x, area.y)});
    }
    c.updates.swap(views);
    c.updated_key = paint_history->current;
}
void App::replay_paint(DrawingKey before, bool redo) {
    if (!paint_history)
        return;
    try {
        auto it = cache.find(before.id);
        if (it != cache.end() && paint_history->step(*this, before, it->second, redo)) {
            preview_paint_history(it->second, references());
            return;
        }
    } catch (const std::bad_alloc&) {
        // Discard only the optional preview. The history action succeeded.
    }
    paint_history.reset();
}
}  // namespace retas::studio
