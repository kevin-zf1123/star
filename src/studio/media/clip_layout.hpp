#pragma once
#include "clip.hpp"
#include <array>
#include <map>

namespace retas::studio::media {
// CSP IDs are local to one CLIP. A live layer keeps its runtime identity
// through a rename, reorder, undo, and ordinary edits. On reopen, bind
// fresh identities to the native layers while decoding the document.
using ClipAddress = std::array<std::int64_t, 3>;  // layer, cel, timeline folder
struct ClipLayout {
    struct Entry {
        ClipAddress address{};
        retas::Layer saved;
        // Plane exports share their owner's native vertex pool.
        std::shared_ptr<const Bytes> geometry;
    };
    std::map<std::uint64_t, Entry> art;
    // Reuse the embedded native snapshot across opacity and placement edits.
    // A new pinned revision is a different shared object.
    std::map<std::weak_ptr<const Bytes>, std::string, std::owner_less<void>> light_pins;
    // A STAR draft exposure can refer to the same drawing as its original
    // track. CSP owns one distinct cel in each of those folders.
    using DuplicateKey = std::pair<std::uint64_t, std::size_t>;
    std::map<DuplicateKey, std::uint64_t> duplicates;
    using DuplicateAddress = std::tuple<std::size_t, std::size_t, std::size_t, ClipAddress>;
    std::vector<DuplicateAddress> duplicate_addresses(const DocumentData& data) const {
        std::vector<DuplicateAddress> result;
        if (duplicates.empty())
            return result;
        for (std::size_t i = 0; i < data.layers.size(); ++i) {
            const auto& layer = data.layers[i];
            auto bind = [&](auto key, std::size_t part) {
                for (auto it = duplicates.lower_bound({key, 0}); it != duplicates.end() && it->first.first == key; ++it)
                    if (auto entry = art.find(it->second); entry != art.end())
                        result.emplace_back(i, part, it->first.second, entry->second.address);
            };
            bind(layer.common.runtime_identity, 0);
            for (std::size_t j = 0; j < layer.planes.size(); ++j)
                if (layer.planes[j].common.runtime_identity != layer.common.runtime_identity)
                    bind(layer.planes[j].common.runtime_identity, j + 1);
        }
        return result;
    }
    std::vector<std::int64_t> pages;
    std::vector<TimelineStage> stages;
    std::int64_t pen{};
    struct Media {
        std::int64_t layer{}, track{}, item{};
        std::string object;
    };
    std::vector<Media> media;
    std::vector<MediaClip> sources;
    void remember(const retas::Layer& layer, ClipAddress address) {
        if (address[0] > 0 && address[1] > 0 && address[2] > 0)
            art.insert_or_assign(layer.common.runtime_identity, Entry{address, layer, {}});
    }
    std::vector<ClipAddress> addresses(const DocumentData& data) const {
        std::vector<ClipAddress> ids;
        for (const auto& l : data.layers) {
            auto it = art.find(l.common.runtime_identity);
            ids.push_back(it == art.end() ? ClipAddress{} : it->second.address);
        }
        return ids;
    }
    std::vector<std::tuple<std::size_t, std::size_t, ClipAddress>> plane_addresses(const DocumentData& data) const {
        std::vector<std::tuple<std::size_t, std::size_t, ClipAddress>> ids;
        for (std::size_t i = 0; i < data.layers.size(); ++i) {
            // A simple raster and its only plane can share CommonElement.
            // Such a source has exactly one native address, owned by the layer.
            if (art.contains(data.layers[i].common.runtime_identity))
                continue;
            for (std::size_t j = 0; j < data.layers[i].planes.size(); ++j) {
                auto at = art.find(data.layers[i].planes[j].common.runtime_identity);
                if (at != art.end())
                    ids.emplace_back(i, j, at->second.address);
            }
        }
        return ids;
    }
    void restore(const DocumentData& data, std::span<const ClipAddress> ids) {
        if (ids.size() != data.layers.size())
            throw std::invalid_argument("clip.invalidDocument");
        for (std::size_t i = 0; i < ids.size(); ++i)
            remember(data.layers[i], ids[i]);
    }
};
// Only the worker receives a modifiable copy of the binding table. It
// becomes the new baseline together with the matching file bytes.
struct CopyRequired : std::invalid_argument {
    CopyRequired() : std::invalid_argument("clip.saveCopy") {}
};
Bytes update_clip(std::span<const std::uint8_t>, const ImportedAnimation&, NativePreferenceEncoding, const ClipLayout&,
                  ClipLayout&, bool media_changed);
}  // namespace retas::studio::media
