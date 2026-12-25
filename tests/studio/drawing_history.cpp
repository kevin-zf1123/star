#include "retas/byte_storage.hpp"
#include "../../src/document/selection/clipboard_stack.hpp"
#include "retas/layer_plane.hpp"
#include "retas/studio/stroke_queue.hpp"
#include "retas/vector_geometry.hpp"
#include "support.hpp"
#include <chrono>
#include <iostream>
#include <thread>

using namespace retas;
using namespace retas::studio;
namespace {
void pen(Project& project, StrokeQueue& queue, int n) {
    using namespace std::chrono_literals;
    StrokeOptions s;
    s.tool = Tool::Pen;
    s.pen.width_px = 3;
    s.pen.sampling = s.pen.pressure = s.pen.magnet = false;
    const auto y = 5. + n * 2.;
    auto contact = queue.begin(project, s, {{10, y}, 1}, {}, "ink");
    for (int i = 1; i < 8; ++i)
        contact->feed({{10. + 19 * i, y + (i % 3)}, 1});
    contact->end({{162, y}, 1});
    auto end = std::chrono::steady_clock::now() + 10s;
    while (std::chrono::steady_clock::now() < end) {
        if (auto u = contact->poll(project); u && u->complete) {
            require(u->changed, "empty pen contact");
            return;
        }
        std::this_thread::sleep_for(200us);
    }
    throw std::runtime_error("pen worker timed out");
}
void drawing_history() {
    constexpr unsigned count = 64, tail_size = 256 * 1024;
    auto project = Project::create(192, 160, 144, 1, true);
    auto& d = *project.active().document;
    // The vector pools grow in the middle of the archive. Opaque bytes at
    // the end and an untouched raster sibling must survive every revision.
    auto& layer = d.data.layers.front();
    auto archive = decode_vector_line_archive(layer);
    archive.layer_suffix.resize(tail_size);
    for (unsigned i = 0; i < tail_size; ++i)
        archive.layer_suffix[i] = std::uint8_t(i * 73 + i / 37);
    layer.specific = encode_vector_line_archive(archive);
    auto raster = make_layer(d.data.base, {});
    raster.common.flags[1] = 0;
    raster.planes[0].raster->set_pixel(23, 51, Pixel::rgba8(18, 29, 93));
    d.data.layers.push_back(std::move(raster));
    const auto& art = d.data;
    auto tile = [&]() -> const RasterTile& { return art.layers.at(1).planes.at(0).raster->tiles.begin()->second; };
    auto original = encode_cel(art);
    const auto base = byte_storage_usage().resident;
    auto check_memory = [&]() {
        auto retained = byte_storage_usage().resident;
        std::cout << "retained byte buffers " << retained - base << " sibling owners " << tile().use_count()
                  << std::endl;
        require(retained < base + 12 * tail_size, "unchanged archive bytes repeated in drawing history");
        require(tile().use_count() < 10, "unchanged raster index repeated in drawing history");
    };
    {
        StrokeQueue queue;
        for (unsigned i = 0; i < count; ++i)
            pen(project, queue, i);
    }
    check_memory();
    auto result = encode_cel(art);
    require(result != original && d.history_revision() == count, "pen count changed");
    auto undo = [&] {
        for (unsigned i = 0; i < count; ++i) {
            require(d.can_undo(), "step discarded to meet memory budget");
            d.undo();
        }
        require(!d.can_undo() && encode_cel(art) == original, "first snapshot was not restored byte for byte");
    };
    undo();
    check_memory();
    for (unsigned i = 0; i < count; ++i)
        d.redo();
    require(result == encode_cel(art) && !d.can_redo(), "redo changed the edited graph");
    check_memory();
    d.undo();
    auto branch = encode_cel(art);
    {
        StrokeQueue queue;
        pen(project, queue, 70);
    }
    require(!d.can_redo(), "new branch retained the wrong redo");
    d.undo();
    require(branch == encode_cel(art), "branch damaged the shared prefix");
    d.redo();
    undo();
}
void repeated_layer_paste() {
    constexpr std::size_t count = 16, payload = 128 * 1024;
    auto cut = Project::create(192, 160, 144, 2, true);
    auto& src = *cut.drawings().front().document;
    auto& dest = *cut.drawings().back().document;
    auto& layer = src.data.layers.front();
    auto graph = decode_vector_line_archive(layer);
    graph.layer_suffix.resize(payload, 0x5a);
    layer.specific = encode_vector_line_archive(graph);
    selection_copy_detail::PlaneTargets planes;
    for (std::size_t i = 0; i < layer.planes.size(); ++i)
        planes[0].push_back(i);
    auto clip = selection_copy_detail::copy_stack(src.data, planes, {layer.common.runtime_identity}, {});
    require(bool(clip), "no drawing layer packet");
    auto resident = byte_storage_usage().resident;
    for (std::size_t i = 0; i < count; ++i)
        require(dest.paste_settled(*clip, "paste"), "paste failed");
    auto check = [&] {
        // One independent copy per layer, including layers held by redo.
        require(byte_storage_usage().resident < resident + 3 * count * payload,
                "each paste retained every previous drawing layer");
    };
    check();
    for (std::size_t i = 0; i < count; ++i) {
        dest.undo();
        require(dest.data.layers.size() == count - i, "undo detached the wrong number of layers");
    }
    check();
    for (std::size_t i = 0; i < count; ++i)
        dest.redo();
    require(dest.data.layers.size() == count + 1 && dest.data.layers.back().specific == layer.specific,
            "redo changed the original drawing payload");
    check();
}
void trimmed_raster_history() {
    auto project = Project::create(192, 160, 144, 1, false);
    auto& d = *project.active().document;
    constexpr int count = 18, limit = 5;
    d.set_history_limit(limit);
    const auto ink = Pixel::rgba8(21, 57, 192);
    for (int i = 0; i < count; ++i) {
        d.transact("ink", [&](DocumentData& doc) { doc.active_plane()->raster->set_pixel(10 + i, 25, ink); },
                   HistorySelection::PreserveCurrent);
        if (i == count - 3)
            d.mark_saved("ink.cel", std::make_shared<const Bytes>(encode_cel(d.data)),
                         std::make_shared<const DocumentData>(d.data));
    }
    const auto saved = d.data.original;
    const auto baseline = d.data.original_content;
    auto check = [&](int n) {
        require(d.data.original == saved && d.data.original_content == baseline, "history changed the save baseline");
        auto& raster = *d.data.active_plane()->raster;
        for (int x = 0; x < count; ++x)
            require((raster.pixel(10 + x, 25) == ink) == (x < n), "retained raster step changed its neighbors");
    };
    check(count);
    for (int n = count; n > count - limit; --n) {
        require(d.can_undo(), "trim removed a recent stroke");
        d.undo();
        check(n - 1);
    }
    require(!d.can_undo(), "history retained too many steps");
    for (int n = count - limit; n < count; ++n) {
        require(d.can_redo(), "missing raster redo step");
        d.redo();
        check(n + 1);
    }
    require(!d.can_redo(), "redo crossed the last stroke");
}
}  // namespace
int main() try {
    configure_byte_storage({true, 0x7fffffffu, 1024});
    drawing_history();
    trimmed_raster_history();
    repeated_layer_paste();
    const auto usage = byte_storage_usage();
    require(!usage.backed && !usage.resident, "document close retained stroke buffers");
    configure_byte_storage({});
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
