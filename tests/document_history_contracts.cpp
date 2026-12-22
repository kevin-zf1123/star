#include "retas/document.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/floating.hpp"
#include "retas/clipboard.hpp"
#include "retas/preview.hpp"
#include "retas/fill.hpp"
#include <cstdlib>
#include <chrono>
#include <iostream>
#include <new>
#include <stdexcept>

namespace {
// This executable is single-threaded. Fault injection is enabled only around
// the operation under test, never while preparing or checking its fixtures.
long fail_after = -1;
bool injected_failure{};
long stop_after = -1;
std::stop_source* allocation_stop{};
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
const std::string label = "History allocation regression with a label longer than the small string buffer";
const auto red = retas::Pixel::rgba8(255, 0, 0), blue = retas::Pixel::rgba8(0, 0, 255);

struct FloatingState {
    bool active{}, same_source{};
    int kind{};
    std::array<int, 2> delta{};
    retas::Rect tight, capture;
    std::shared_ptr<const std::vector<retas::Layer>> content;
    std::vector<std::vector<std::size_t>> sources;
    bool operator==(const FloatingState&) const = default;
};
FloatingState floating_state(const retas::Document& document) {
    if (!document.has_floating_selection())
        return {};
    const auto& floating = *document.floating_selection();
    FloatingState result{true,
                         floating.same_document_source,
                         int(floating.kind),
                         floating.delta,
                         floating.tight_bounds,
                         floating.capture_frame,
                         floating.layers,
                         {}};
    if (floating.sources)
        for (const auto& source : *floating.sources) {
            auto indices = source.planes;
            indices.insert(indices.begin(), source.layer);
            result.sources.push_back(std::move(indices));
        }
    return result;
}

struct State {
    retas::Pixel pixel;
    bool dirty, undo, redo;
    std::uint64_t generation;
    std::uint64_t grid_generation;
    std::vector<retas::Pixel> past, future;
    std::vector<int> selection;
    std::vector<std::uint64_t> topology;
    retas::GridState grid;
    std::vector<retas::GridState> past_grid, future_grid;
    retas::GuideState guide;
    std::uint64_t guide_generation{};
    std::vector<retas::GuideState> past_guide, future_guide;
    retas::RegionSelection region;
    std::uint64_t region_generation{};
    std::vector<retas::RegionSelection> past_region, future_region;
    FloatingState floating;
    std::uint64_t floating_generation{};
    std::vector<FloatingState> past_floating, future_floating;
    std::vector<retas::LayerProperties> properties, past_properties, future_properties;
    std::vector<retas::PlaneProperties> plane_properties, past_plane_properties, future_plane_properties;
    std::vector<retas::Bytes> vector_payloads, past_vector_payloads, future_vector_payloads;
    bool operator==(const State&) const = default;
};
retas::Pixel pixel(const retas::Document& document) {
    return document.data.layers[0].planes[0].raster->pixel(0, 0);
}
std::vector<int> selection(const retas::DocumentData& data) {
    std::vector<int> result{data.current_layer};
    for (const auto& layer : data.layers) {
        result.push_back(layer.current_plane);
        result.push_back(layer.common.flags[2]);
        for (const auto& plane : layer.planes)
            result.push_back(plane.common.flags[2]);
    }
    return result;
}
std::vector<std::uint64_t> topology(const retas::DocumentData& data) {
    std::vector<std::uint64_t> result{data.layers.size()};
    for (const auto& layer : data.layers) {
        result.insert(result.end(), {layer.family, layer.opaque, layer.planes.size()});
        for (const auto& plane : layer.planes)
            result.insert(result.end(), {plane.family, plane.opaque});
    }
    return result;
}
State state(const retas::Document& document) {
    State result{};
    result.pixel = pixel(document);
    result.dirty = document.modified();
    result.undo = document.can_undo();
    result.redo = document.can_redo();
    result.generation = document.state_generation();
    result.grid_generation = document.grid_generation();
    result.selection = selection(document.data);
    result.topology = topology(document.data);
    result.grid = document.grid;
    result.guide = document.guide;
    result.guide_generation = document.guide_generation();
    result.region = document.region_selection;
    result.region_generation = document.region_selection_generation();
    result.floating = floating_state(document);
    result.floating_generation = document.floating_selection_generation();
    for (const auto& layer : document.data.layers)
        result.vector_payloads.push_back(layer.specific);
    for (std::size_t i = 0; i < document.data.layers.size(); ++i)
        result.properties.push_back(document.layer_properties(i));
    for (std::size_t i = 0; i < document.data.layers.size(); ++i)
        for (std::size_t j = 0; j < document.data.layers[i].planes.size(); ++j)
            result.plane_properties.push_back(document.plane_properties(i, j));
    auto past = document, future = document;
    while (past.can_undo()) {
        past.undo();
        for (std::size_t i = 0; i < past.data.layers.size(); ++i)
            for (std::size_t j = 0; j < past.data.layers[i].planes.size(); ++j)
                result.past_plane_properties.push_back(past.plane_properties(i, j));
        for (std::size_t i = 0; i < past.data.layers.size(); ++i)
            result.past_properties.push_back(past.layer_properties(i));
        result.past.push_back(pixel(past));
        result.past_grid.push_back(past.grid);
        result.past_guide.push_back(past.guide);
        result.past_region.push_back(past.region_selection);
        result.past_floating.push_back(floating_state(past));
    }
    while (future.can_redo()) {
        future.redo();
        for (std::size_t i = 0; i < future.data.layers.size(); ++i)
            for (std::size_t j = 0; j < future.data.layers[i].planes.size(); ++j)
                result.future_plane_properties.push_back(future.plane_properties(i, j));
        for (std::size_t i = 0; i < future.data.layers.size(); ++i)
            result.future_properties.push_back(future.layer_properties(i));
        result.future.push_back(pixel(future));
        result.future_grid.push_back(future.grid);
        result.future_guide.push_back(future.guide);
        result.future_region.push_back(future.region_selection);
        result.future_floating.push_back(floating_state(future));
    }
    auto vector_past = document, vector_future = document;
    while (vector_past.can_undo()) {
        vector_past.undo();
        for (const auto& layer : vector_past.data.layers)
            result.past_vector_payloads.push_back(layer.specific);
    }
    while (vector_future.can_redo()) {
        vector_future.redo();
        for (const auto& layer : vector_future.data.layers)
            result.future_vector_payloads.push_back(layer.specific);
    }
    return result;
}
retas::Document fresh() {
    return retas::Document(retas::make_document(1, 1));
}
retas::FloatingSelection foreign_payload(std::size_t count = 1) {
    auto payload = retas::make_document(2, 2, 64);
    payload.active_plane()->raster->set_pixel(0, 0, red);
    retas::FloatingSelection exported;
    exported.kind = retas::FloatingKind::General;
    exported.layers = std::make_shared<const std::vector<retas::Layer>>(count, payload.layers[0]);
    exported.capture_frame = {0, 0, 2, 2};
    exported.tight_bounds = {0, 0, 1, 1};
    return exported;
}
retas::Document pasted_document() {
    auto d = retas::Document(retas::make_document(8, 8));
    d.paste_foreign_floating(foreign_payload(), label);
    return d;
}
constexpr std::uint64_t vector_before = 0x123456789abcdef0ull, vector_after = 0x9876fedcba543210ull;
retas::Document vector_document(std::uint32_t family = 0x21210001u, bool empty = false) {
    auto data = retas::make_document(1, 1);
    retas::Layer owner;
    owner.family = family == 0x40000001u ? 0x40004000u : 0x22100000u;
    retas::Writer record, lines, header, body, extension, extra_body, payload;
    record.i32(0);
    record.u32(0x7fc12345);
    record.u64(vector_before);
    for (int i = 0; i < 4; ++i)
        record.i32(i);
    record.raw(retas::Bytes{0x91, 0x82});
    lines.i32(0);
    lines.section(record.data);
    for (int i = 0; i < 6; ++i) {
        header.i32(i == 5 && !empty ? 0 : -1);
        body.section(i == 5 && !empty ? lines.data : retas::Bytes{});
    }
    payload.section(header.data);
    if (family == 0x40000001u) {
        extension.i32(-1);
        payload.section(extension.data);
        extra_body.section({});
    }
    payload.section(body.data);
    if (family == 0x40000001u)
        payload.section(extra_body.data);
    payload.raw(retas::Bytes{0x73, 0x84});
    owner.specific = payload.data;
    retas::Plane plane;
    plane.family = family;
    plane.common.flags[4] = 1;
    plane.common.color = vector_before;
    plane.common.name = retas::ascii("vector line");
    retas::Writer topology, list, bundle, specific;
    topology.i32(0);
    topology.i32(0);
    list.i32(empty ? 0 : 1);
    if (!empty)
        list.i32(0);
    bundle.section(topology.data);
    bundle.section(list.data);
    if (family == 0x40000001u) {
        specific.section(bundle.data);
        specific.i32(0);
    } else
        specific.raw(bundle.data);
    plane.specific = specific.data;
    plane.suffix = {0x52};
    owner.planes.push_back(plane);
    data.layers.push_back(std::move(owner));
    data.current_layer = 1;
    return retas::Document(std::move(data));
}
std::uint64_t vector_line_color(const retas::DocumentData& data) {
    const auto& layer = data.layers[1];
    retas::Reader owner(layer.specific);
    (void)owner.section();
    if (layer.family == 0x40004000u)
        (void)owner.section();
    auto bodies = owner.section();
    for (int i = 0; i < 5; ++i)
        (void)bodies.section();
    auto lines = bodies.section();
    (void)lines.i32();
    auto record = lines.section();
    record.i32();
    record.u32();
    return record.u64();
}
void vector_property(retas::Document& d) {
    auto property = d.plane_properties(1, 0);
    property.name = retas::ascii("accepted vector property name");
    property.color = vector_after;
    d.set_plane_properties(1, 0, std::move(property), label);
}
retas::Document floatable() {
    auto d = fresh();
    d.data.layers[0].common.flags[2] = 1;
    d.data.active_plane()->common.flags[2] = 1;
    d.data.active_plane()->raster->set_pixel(0, 0, red);
    d.set_region_selection(retas::full_selection(1, 1));
    return d;
}
retas::Document selectable() {
    auto data = retas::make_document(1, 1);
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    data.layers.push_back(data.layers[0]);
    return retas::Document(std::move(data));
}
void select_latest(retas::Document& document, int current) {
    document.data.current_layer = current;
    for (int i = 0; i < 2; ++i) {
        auto& layer = document.data.layers[i];
        layer.current_plane = (current + i) % 2;
        layer.common.flags[2] = i == current ? 1 : -7;
        layer.planes[0].common.flags[2] = current + i;
        layer.planes[1].common.flags[2] = current - i;
    }
}
void paint_preserving(retas::Document& document, retas::Pixel color) {
    document.transact(
        label, [&](auto& data) { data.layers[0].planes[0].raster->set_pixel(0, 0, color); },
        retas::HistorySelection::PreserveCurrent);
}
void paired_paint(retas::Document& document) {
    auto before = document.data;
    const auto selected = document.region_selection;
    auto after = selected;
    auto mask = *selected.mask;
    mask.materialize_block(0, 0);
    after.mask = std::make_shared<const retas::BinaryMask>(std::move(mask));
    try {
        document.data.layers[0].planes[0].raster->set_pixel(0, 0, red);
        document.commit_raster_selection(std::move(before), selected, std::move(after), label);
    } catch (...) {
        std::swap(document.data, before);
        throw;
    }
}
retas::Document paired_base(int depth = 32) {
    auto d = retas::Document(retas::make_document(1, 1, depth));
    d.region_selection = {retas::SelectionLayerState::VectorIndicated,
                          {0, 0, 1, 1},
                          {},
                          std::make_shared<const retas::BinaryMask>(1, 1),
                          {1, 1}};
    return d;
}
void paint(retas::Document& document, retas::Pixel color) {
    document.transact(label, [&](retas::DocumentData& data) { data.active_plane()->raster->set_pixel(0, 0, color); });
}
void move_grid(retas::Document& document, int dx, int dy) {
    const auto before = document.grid;
    try {
        retas::move_grid(document.grid, dx, dy);
        document.commit_grid_move(before.origin, label);
    } catch (...) {
        document.grid = before;
        throw;
    }
}
void create_guide(retas::Document& d) {
    auto before = d.guide;
    try {
        d.guide.records.push_back({{17, 0, 144}, 1, 0});
        d.commit_guide_created(d.guide.records.size() - 1, label);
    } catch (...) {
        d.guide = std::move(before);
        throw;
    }
}
void move_guide(retas::Document& d) {
    auto before = d.guide;
    try {
        retas::move_guide(d.guide, 9, -5);
        d.commit_guide_move(before.origin, label);
    } catch (...) {
        d.guide = std::move(before);
        throw;
    }
}
void edit_guide(retas::Document& d, retas::GuideEditMode mode) {
    auto before = d.guide;
    try {
        const auto selected = retas::selected_guides(d.guide);
        if (mode == retas::GuideEditMode::Removed)
            d.guide.records.erase(d.guide.records.begin());
        else
            d.guide.records[0].position = {3, 2, 144};
        d.commit_guide_edit(selected, mode, label);
    } catch (...) {
        d.guide = std::move(before);
        throw;
    }
}
retas::Document guided() {
    auto d = selectable();
    d.guide.records = {{{17, 0, 144}, 1, 1}, {{29, 0, 72}, 0, 0}};
    return d;
}
template <class Factory, class Operation, class Success>
void sweep(Factory factory, Operation operation, Success success) {
    // The standard libraries perform different numbers of allocations for
    // the same edit. Continue until the edit succeeds without an injected
    // failure, checking rollback after every failed allocation.
    for (long allocation = 0;; ++allocation) {
        auto document = factory();
        const auto before = state(document);
        try {
            injected_failure = false;
            fail_after = allocation;
            operation(document);
            fail_after = -1;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            if (!injected_failure)
                throw;
            check(state(document) == before,
                  "failed history operation preserves pixels, traversable history, dirty and generation");
            continue;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        check(allocation > 0, "fault sweep exercises an actual allocation failure");
        success(document);
        return;
    }
}
retas::Document mixed_planes() {
    using namespace retas;
    auto d = fresh();
    paint(d, red);
    paint(d, blue);
    d.undo();
    auto owner = d.data.layers[0];
    owner.planes.resize(4, owner.planes[0]);
    for (std::size_t i = 0; i < 4; ++i) {
        auto& p = owner.planes[i];
        p.common.name = Bytes{std::uint8_t('A' + i)};
        p.common.x = int(i) * 3;
        p.common.y = -int(i);
        p.common.suffix = Bytes{std::uint8_t(i + 1)};
        p.common.flags[2] = i == 0;
        p.suffix = Bytes{std::uint8_t(i + 11)};
        p.visibility_modified = i & 1;
        p.frame_modified = i & 2;
        p.vanishing_modified = i == 3;
    }
    owner.planes[1].raster.reset();
    owner.planes[1].family = 0x40000002;
    owner.planes[1].specific = {0x91, 0x82};
    auto& high = owner.planes[2];
    high.raster.emplace(3, 2, 64, 222);
    high.common.depth = 64;
    high.common.width = 3;
    high.common.height = 2;
    high.common.resolution = 222;
    high.raster->set_pixel(1, 0, Pixel{0x1111, 0x2345, 0xabcd, 0x6789});
    owner.planes[3].raster.reset();
    owner.planes[3].opaque = true;
    owner.planes[3].opaque_record = {0x93, 0x84, 0x75};
    d.data.layers.push_back(std::move(owner));
    d.data.current_layer = 1;
    return d;
}
retas::Bytes plane_record(retas::Plane plane) {
    auto data = retas::make_document(1, 1);
    plane.common.flags[2] = 0;
    data.layers[0].planes.clear();
    data.layers[0].planes.push_back(std::move(plane));
    return retas::encode_cel(data);
}
void check_planes(const retas::Document& d, const std::vector<retas::Plane>& original, std::string_view order) {
    const auto& planes = d.data.layers[1].planes;
    check(planes.size() == order.size(), "mixed plane operation preserves exact slot count");
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto found = std::find_if(original.begin(), original.end(), [&](const auto& p) {
            return p.common.name == retas::Bytes{std::uint8_t(order[i])};
        });
        check(found != original.end(), "expected mixed plane identity exists");
        const auto& expected = *found;
        const auto& actual = planes[i];
        check(plane_record(actual) == plane_record(expected) &&
                  actual.raster.has_value() == expected.raster.has_value(),
              "mixed plane transfer preserves opaque/native payload and Raster engagement");
        check(actual.pixels_changed == expected.pixels_changed &&
                  actual.visibility_modified == expected.visibility_modified &&
                  actual.frame_modified == expected.frame_modified &&
                  actual.vanishing_modified == expected.vanishing_modified,
              "mixed plane transfer retains runtime owner dirtiness");
        if (actual.raster)
            check(actual.raster->width == expected.raster->width && actual.raster->height == expected.raster->height &&
                      actual.raster->depth == expected.raster->depth &&
                      actual.raster->resolution == expected.raster->resolution &&
                      actual.raster->color_order == expected.raster->color_order &&
                      actual.raster->tiles == expected.raster->tiles,
                  "mixed plane transfer preserves raster metadata and tile backing identity");
    }
}
template <class Factory, class Operation, class Success>
void sweep_planes(Factory factory, Operation operation, Success success) {
    std::vector<retas::Plane> original;
    std::string before_order;
    sweep(
        [&] {
            auto d = factory();
            original = d.data.layers[1].planes;
            before_order.clear();
            for (const auto& p : original)
                before_order.push_back(char(p.common.name[0]));
            return d;
        },
        [&](auto& d) {
            try {
                operation(d);
            } catch (const std::bad_alloc&) {
                fail_after = -1;
                check_planes(d, original, before_order);
                throw;
            }
        },
        [&](auto& d) { success(d, original); });
}
void mixed_plane_history_checks() {
    sweep_planes(
        mixed_planes, [](auto& d) { d.order_planes(1, {3, 2, 1, 0}, label); },
        [](auto& d, const auto& original) {
            check_planes(d, original, "DCBA");
            d.undo();
            check_planes(d, original, "ABCD");
            d.redo();
            check_planes(d, original, "DCBA");
            d.undo();
            check_planes(d, original, "ABCD");
        });
    for (const auto index : {0u, 2u, 4u}) {
        const auto insert = [=](auto& d) {
            auto plane = d.data.layers[1].planes[2];
            d.insert_plane(1, index, std::move(plane), label);
        };
        const auto inserted = [=] {
            auto d = mixed_planes();
            insert(d);
            return d;
        };
        const auto expected = index == 0 ? "CABCD" : index == 2 ? "ABCCD" : "ABCDC";
        sweep_planes(mixed_planes, insert, [=](auto& d, const auto& original) {
            check_planes(d, original, expected);
            d.undo();
            check_planes(d, original, "ABCD");
            d.redo();
            check_planes(d, original, expected);
        });
        sweep_planes(
            inserted, [](auto& d) { d.undo(); },
            [=](auto& d, const auto& original) {
                check_planes(d, original, "ABCD");
                d.redo();
                check_planes(d, original, expected);
            });
        sweep_planes(
            [=] {
                auto d = inserted();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [=](auto& d, const auto& original) {
                check_planes(d, original, expected);
                d.undo();
                check_planes(d, original, "ABCD");
            });
    }
    const auto deletable = [] {
        auto d = mixed_planes();
        auto& owner = d.data.layers[1];
        owner.current_plane = 2;
        for (std::size_t i = 0; i < owner.planes.size(); ++i)
            owner.planes[i].common.flags[2] = i == 1 || i == 2;
        return d;
    };
    std::vector<retas::Plane> deletion_original;
    const auto deleted = [&] {
        auto d = deletable();
        deletion_original = d.data.layers[1].planes;
        d.delete_selected_planes(label);
        return d;
    };
    sweep_planes(
        deletable, [](auto& d) { d.delete_selected_planes(label); },
        [](auto& d, const auto& original) {
            check_planes(d, original, "AD");
            d.undo();
            check_planes(d, original, "ABCD");
            d.redo();
            check_planes(d, original, "AD");
            check(d.data.layers[1].current_plane == 0 && d.data.layers[1].planes[0].common.flags[2],
                  "mixed group deletion retains sequential selection repair");
        });
    sweep_planes(
        deleted, [](auto& d) { d.undo(); },
        [&](auto& d, const auto&) {
            check_planes(d, deletion_original, "ABCD");
            d.redo();
            check_planes(d, deletion_original, "AD");
        });
    sweep_planes(
        [&] {
            auto d = deleted();
            d.undo();
            return d;
        },
        [](auto& d) { d.redo(); },
        [](auto& d, const auto& original) {
            check_planes(d, original, "AD");
            d.undo();
            check_planes(d, original, "ABCD");
            d.redo();
            check_planes(d, original, "AD");
        });
}
void prepared_publication_checks() {
    using namespace retas;
    for (int selected_state = 0; selected_state <= 4; ++selected_state) {
        auto d = selectable();
        paint_preserving(d, red);
        paint_preserving(d, blue);
        d.undo();
        select_latest(d, 1);
        auto mask = std::make_shared<BinaryMask>(520, 270);
        mask->set(256, 255);
        mask->materialize_block(2, 1);
        d.set_region_selection({SelectionLayerState(selected_state), {250, 250, 10, 10}, {-7, 9}, mask, {520, 270}});
        const auto before = state(d);
        auto candidate = d.data;
        candidate.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
        candidate.layers[0].runtime_vector_high_water[0] = 123;
        select_latest(d, 0);
        const auto latest = selection(d.data);
        const auto selected = d.region_selection;
        const auto generation = d.state_generation();
        // A prepared packet may carry old activation markers. Publication owns
        // no snapshot or label allocation, even with both directions populated.
        fail_after = 0;
        d.publish_prepared_without_history(std::move(candidate), generation);
        const bool no_alloc = fail_after == 0;
        fail_after = -1;
        check(no_alloc && d.state_generation() == generation + 1,
              "prepared publication consumes storage without allocation and advances content generation");
        check(
            d.region_selection == selected && d.region_selection.mask == mask &&
                d.region_selection_generation() == before.region_generation && selection(d.data) == latest,
            "prepared publication preserves all five selection states, immutable mask topology and current activation");
        check(d.modified() == before.dirty && d.can_undo() && d.can_redo() &&
                  d.grid_generation() == before.grid_generation && d.guide_generation() == before.guide_generation &&
                  d.floating_selection_generation() == before.floating_generation,
              "prepared publication preserves dirty tokens, helper generations and both history directions");
        check(d.data.layers[0].runtime_vector_high_water[0] == 123 && pixel(d) == Pixel::rgba8(1, 2, 3),
              "prepared native pool H and content are published together");
        auto undo_copy = d;
        undo_copy.undo();
        check(!pixel(undo_copy).a && undo_copy.can_redo(),
              "old Undo remains actually replayable after no-history publication");
        undo_copy.redo();
        check(pixel(undo_copy) == Pixel::rgba8(1, 2, 3), "Undo lazy opposite retains newly published content for Redo");
        auto redo_copy = d;
        redo_copy.redo();
        check(pixel(redo_copy) == blue && redo_copy.can_undo(),
              "old Redo remains actually replayable after no-history publication");
    }
    for (int failure = 0; failure < 4; ++failure) {
        auto d = fresh();
        paint(d, red);
        d.undo();
        auto candidate = d.data;
        candidate.layers[0].specific = {0x73, 0x84};
        const auto before = state(d);
        const auto generation = d.state_generation();
        std::stop_source stopped;
        if (failure == 0)
            stopped.request_stop();
        if (failure == 2)
            candidate.layers.push_back(candidate.layers[0]);
        const auto entered_candidate = encode_cel(candidate);
        bool rejected{};
        try {
            if (failure == 3)
                d.publish_prepared_without_history(std::move(d.data), generation);
            else
                d.publish_prepared_without_history(std::move(candidate), generation + (failure == 1),
                                                   stopped.get_token());
        } catch (const std::exception&) {
            rejected = true;
        }
        check(
            rejected && state(d) == before && encode_cel(candidate) == entered_candidate,
            "cancelled, stale, incompatible or self-aliased publication preserves source, candidate and traversable history");
    }
    {
        auto d = fresh();
        auto candidate = d.data;
        const auto captured = d.state_generation();
        auto next = d.data;
        next.layers[0].runtime_vector_high_water[1] = 7;
        d.publish_prepared_without_history(std::move(next), captured);
        const auto before = state(d);
        bool rejected{};
        try {
            d.publish_prepared_without_history(std::move(candidate), captured);
        } catch (const std::logic_error&) {
            rejected = true;
        }
        check(rejected && state(d) == before && !candidate.layers.empty(),
              "publication invalidates an older generation-bound prepared session without consuming it");
    }
    {
        auto d = fresh();
        paint(d, red);
        d.undo();
        const auto before = state(d);
        bool failed{};
        try {
            fail_after = 0;
            auto candidate = d.data;
            d.publish_prepared_without_history(std::move(candidate), d.state_generation());
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        fail_after = -1;
        check(failed && state(d) == before, "candidate preparation allocation failure preserves source and old Redo");
        auto candidate = d.data;
        const auto bytes = encode_cel(candidate);
        std::stop_source stopped;
        stopped.request_stop();
        failed = false;
        try {
            fail_after = 0;
            d.publish_prepared_without_history(std::move(candidate), d.state_generation(), stopped.get_token());
        }
        // MSVC runtime_error may allocate outside the overridden operator new.
        // Both cancellation and exception-allocation failure must preserve state.
        catch (const std::bad_alloc&) {
            failed = true;
        } catch (const std::runtime_error& e) {
            failed = std::string_view(e.what()) == "Prepared storage publication cancelled";
        }
        fail_after = -1;
        check(failed && state(d) == before && encode_cel(candidate) == bytes,
              "rejected admission with allocation failure enabled does not consume candidate or alter history");
    }
    for (int busy = 0; busy < 4; ++busy) {
        auto d = floatable();
        if (busy < 2) {
            d.begin_floating_selection_move(label);
            if (busy == 1)
                d.begin_floating_transform();
        } else {
            Layer layer;
            layer.family = busy == 2 ? 0x40001000u : 0x40020000u;
            Plane plane;
            plane.family = busy == 2 ? 0x40002008u : 0x40000080u;
            plane.common.width = plane.common.height = plane.common.depth = 0;
            plane.specific =
                busy == 2 ? encode_frame_parameters({{0, 0}, 100, 0}) : encode_vanishing_point_parameters({});
            layer.planes.push_back(std::move(plane));
            d.data.layers.push_back(std::move(layer));
            if (busy == 2)
                d.begin_frame_move({1, 0});
            else
                d.begin_vanishing_point_move({1, 0});
        }
        auto candidate = d.data;
        const auto bytes = encode_cel(candidate);
        const auto before = state(d);
        bool rejected{};
        try {
            d.publish_prepared_without_history(std::move(candidate), d.state_generation());
        } catch (const std::logic_error&) {
            rejected = true;
        }
        check(
            rejected && state(d) == before && encode_cel(candidate) == bytes,
            "floating, transform, Frame and Vanishing owners reject no-history publication before moving storage or adding history");
    }
    for (bool opaque : {false, true}) {
        auto data = make_document(1, 1);
        data.original = std::make_shared<const Bytes>(ascii("original baseline"));
        if (opaque) {
            data.layers[0].opaque = true;
            data.layers[0].opaque_record = ascii("unknown owner");
        }
        auto baseline = data;
        baseline.original_content.reset();
        data.original_content = std::make_shared<const DocumentData>(baseline);
        Document d(std::move(data));
        check(d.can_save_exact(), "typed and opaque unchanged baseline permits exact raw save");
        const auto original = d.data.original;
        const auto original_content = d.data.original_content;
        auto h = d.data;
        h.layers[0].runtime_vector_high_water[0] = 23;
        d.publish_prepared_without_history(std::move(h), d.state_generation());
        check(d.can_save_exact() && !d.modified(),
              "runtime-only allocator H publication retains exact raw eligibility and native clean state");
        auto candidate = d.data;
        if (opaque)
            candidate.layers[0].opaque_record.push_back(7);
        else
            candidate.active_plane()->raster->set_pixel(0, 0, blue);
        candidate.original = std::make_shared<const Bytes>(ascii("forged candidate bytes"));
        candidate.original_content.reset();
        d.publish_prepared_without_history(std::move(candidate), d.state_generation());
        check(
            !d.modified() && !d.can_save_exact() && d.data.original == original &&
                d.data.original_content == original_content,
            "no-history typed or opaque content publication retains provenance and rejects stale ExactRaw despite native clean state");
        bool rejected{};
        try {
            d.save(std::filesystem::temp_directory_path() / "retas-no-history-stale-raw.cel", SavePolicy::ExactRaw);
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "actual ExactRaw writer refuses stale baseline after no-history publication");
    }
    {
        auto d = fresh();
        d.insert_layer(1, d.data.layers[0], label);
        auto candidate = d.data;
        candidate.layers[0].runtime_vector_high_water[0] = 7;
        d.publish_prepared_without_history(std::move(candidate), d.state_generation());
        check(d.modified(), "prepared publication retains the existing structural modify contribution");
        d.undo();
        check(!d.modified() && d.data.layers.size() == 1,
              "old structural Undo still pops the same modify contribution");
        d.redo();
        check(d.modified() && d.data.layers.size() == 2, "old structural Redo restores the same modify contribution");
        d.data.layers[0].visibility_modified = true;
        d.data.layers[0].planes[0].frame_modified = true;
        candidate = d.data;
        candidate.layers[0].visibility_modified = false;
        candidate.layers[0].planes[0].frame_modified = false;
        d.publish_prepared_without_history(std::move(candidate), d.state_generation());
        check(d.data.layers[0].visibility_modified && d.data.layers[0].planes[0].frame_modified && d.modified(),
              "publication retains current live owner dirty latches rather than stale candidate flags");
    }
    {
        auto d = Document(decode_cel(encode_cel(make_document(1, 1))));
        paint(d, red);
        paint(d, blue);
        d.undo();
        auto candidate = d.data;
        candidate.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
        d.publish_prepared_without_history(std::move(candidate), d.state_generation());
        const auto directory = std::filesystem::temp_directory_path() /
                               ("retas-document-publication-" +
                                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directory(directory);
        struct RemoveDirectory {
            std::filesystem::path path;
            ~RemoveDirectory() {
                std::error_code ignored;
                std::filesystem::remove_all(path, ignored);
            }
        } cleanup{directory};
        const auto destination = directory / "prepared.cel";
        d.save(destination);
        check(decode_cel(read_file(destination)).active_plane()->raster->pixel(0, 0) == Pixel::rgba8(1, 2, 3),
              "canonical Save writes the actual no-history candidate and reopens its pixels");
        check(d.can_save_exact() && !d.modified() && d.can_undo() && d.can_redo(),
              "canonical Save rebases raw provenance while retaining both preexisting history directions");
        d.undo();
        check(!pixel(d).a && d.modified() && !d.can_save_exact(),
              "post-save old Undo restores actual older pixels and saved-token dirtiness");
        d.redo();
        check(pixel(d) == Pixel::rgba8(1, 2, 3) && !d.modified() && d.can_save_exact(),
              "post-save Redo restores prepared pixels and exact newly saved baseline");
    }
}
}  // namespace

void* operator new(std::size_t size) {
    if (stop_after == 0) {
        stop_after = -1;
        allocation_stop->request_stop();
    } else if (stop_after > 0)
        --stop_after;
    if (fail_after == 0) {
        fail_after = -1;
        injected_failure = true;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (void* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* memory) noexcept {
    std::free(memory);
}
void operator delete[](void* memory) noexcept {
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
    std::free(memory);
}

int main() {
    try {
        mixed_plane_history_checks();
        prepared_publication_checks();
        {
            auto factory = [] {
                auto d = fresh();
                paint(d, red);
                paint(d, blue);
                d.undo();
                return d;
            };
            sweep(
                factory,
                [](auto& d) {
                    d.transact(
                        label, [](auto& data) { data.active_plane()->raster->set_pixel(0, 0, blue); },
                        retas::HistorySelection::PreserveCurrent, std::stop_token{});
                },
                [](auto& d) {
                    check(pixel(d) == blue && d.can_undo() && !d.can_redo(),
                          "stop-aware transaction publishes content and one complete history item");
                    d.undo();
                    check(pixel(d) == red, "stop-aware transaction Undo restores the preceding artwork");
                    d.redo();
                    check(pixel(d) == blue, "stop-aware transaction Redo restores prepared artwork");
                });
            int stopped = 0;
            for (long allocation = 0;; ++allocation) {
                auto d = factory();
                const auto original = state(d);
                std::stop_source source;
                bool rejected = false;
                allocation_stop = &source;
                stop_after = allocation;
                try {
                    d.transact(
                        label, [](auto& data) { data.active_plane()->raster->set_pixel(0, 0, blue); },
                        retas::HistorySelection::PreserveCurrent, source.get_token());
                } catch (const std::runtime_error&) {
                    rejected = true;
                } catch (...) {
                    stop_after = -1;
                    allocation_stop = nullptr;
                    throw;
                }
                stop_after = -1;
                allocation_stop = nullptr;
                if (source.stop_requested()) {
                    ++stopped;
                    check(rejected && state(d) == original,
                          "allocation-triggered stop preserves full content, generations, Undo and real old Redo");
                    continue;
                }
                check(!rejected && stopped > 0 && pixel(d) == blue && !d.can_redo(),
                      "allocation stop sweep reaches complete publication after all admission allocations");
                break;
            }
            auto d = factory();
            const auto original = state(d);
            std::stop_source source;
            source.request_stop();
            bool called = false, rejected = false;
            try {
                d.transact(
                    label, [&](auto&) { called = true; }, retas::HistorySelection::PreserveCurrent, source.get_token());
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            check(rejected && !called && state(d) == original,
                  "pre-requested stop neither invokes operation nor changes history");
            source = std::stop_source{};
            rejected = false;
            try {
                d.transact(
                    label,
                    [&](auto& data) {
                        data.active_plane()->raster->set_pixel(0, 0, blue);
                        source.request_stop();
                    },
                    retas::HistorySelection::PreserveCurrent, source.get_token());
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            check(rejected && state(d) == original,
                  "operation-triggered stop rolls back content before allocation-free history publication");
        }
        for (int depth : {32, 64}) {
            const auto factory = [depth] {
                auto d = paired_base(depth);
                paint(d, blue);
                d.undo();
                return d;
            };
            sweep(factory, paired_paint, [](auto& d) {
                check(pixel(d) == red && d.region_selection.state == retas::SelectionLayerState::VectorIndicated &&
                          d.region_selection.mask->block_present(0, 0) && d.modified() && !d.can_redo(),
                      "paired raster/mask commit waits for complete allocation and truncates redo once");
            });
            const auto changed = [&] {
                auto d = paired_base(depth);
                paired_paint(d);
                return d;
            };
            sweep(
                changed, [](auto& d) { d.undo(); },
                [](auto& d) {
                    check(!pixel(d).a && d.region_selection.state == retas::SelectionLayerState::VectorIndicated &&
                              !d.region_selection.mask->block_present(0, 0) && !d.can_undo() && d.can_redo() &&
                              !d.modified(),
                          "paired Undo atomically restores exact state4, pixels, zero-block absence and saved token");
                });
            sweep(
                [&] {
                    auto d = changed();
                    d.undo();
                    return d;
                },
                [](auto& d) { d.redo(); },
                [](auto& d) {
                    check(pixel(d) == red && d.region_selection.state == retas::SelectionLayerState::VectorIndicated &&
                              d.region_selection.mask->block_present(0, 0) && d.modified() && !d.can_redo(),
                          "paired Redo atomically restores exact mask topology and content token");
                });
            int failures{};
            for (long allocation = 0; allocation < 16; ++allocation) {
                auto d = paired_base(depth);
                auto before = d.data;
                const auto selected = d.region_selection;
                auto mask = *selected.mask;
                mask.materialize_block(0, 0);
                auto after = selected;
                after.mask = std::make_shared<const retas::BinaryMask>(std::move(mask));
                d.data.active_plane()->raster->set_pixel(0, 0, red);
                const auto entry = state(d);
                try {
                    fail_after = allocation;
                    d.commit_raster_selection(std::move(before), selected, after, label);
                    fail_after = -1;
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++failures;
                    check(
                        state(d) == entry && before.active_plane() && !before.active_plane()->raster->pixel(0, 0).a &&
                            !selected.mask->block_present(0, 0),
                        "paired label/history allocation failure preserves live selection, generations and caller rollback");
                    d.data = std::move(before);
                    continue;
                }
                check(failures >= 2,
                      "paired direct commit covers both label allocation and initial history vector growth");
                break;
            }
            auto saved = changed();
            const auto bytes = std::make_shared<const retas::Bytes>(retas::encode_cel(saved.data));
            auto baseline = saved.data;
            baseline.original = bytes;
            saved.mark_saved({}, bytes, std::make_shared<const retas::DocumentData>(std::move(baseline)));
            saved.undo();
            check(saved.data.original == bytes && !saved.can_save_exact() && saved.modified(),
                  "paired Undo keeps newest raw bytes while invalidating changed content eligibility");
            saved.redo();
            check(saved.data.original == bytes && saved.can_save_exact() && !saved.modified(),
                  "paired Redo returns to newest exact raw baseline and saved content token");
        }
        const auto vector_paired = [] {
            auto d = vector_document();
            d.region_selection = {retas::SelectionLayerState::VectorIndicated,
                                  {0, 0, 1, 1},
                                  {},
                                  std::make_shared<const retas::BinaryMask>(1, 1),
                                  {1, 1}};
            paired_paint(d);
            retas::set_vector_plane_line_color(d.data.layers[1], 0, vector_after);
            d.data.layers[0].common.name = retas::ascii("later layer property");
            d.data.layers[0].common.opacity = 37;
            return d;
        };
        sweep(
            vector_paired, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(vector_line_color(d.data) == vector_after &&
                          d.data.layers[0].common.name == retas::ascii("later layer property") &&
                          d.data.layers[0].common.opacity == 37 && !pixel(d).a &&
                          !d.region_selection.mask->block_present(0, 0),
                      "paired replay property preparation is atomic and preserves later vector/layer properties");
            });
        sweep(
            [&] {
                auto d = vector_paired();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(vector_line_color(d.data) == vector_after && pixel(d) == red &&
                          d.region_selection.mask->block_present(0, 0),
                      "paired vector/property Redo retains prepared opposite and mask storage");
            });
        const auto planes_deletable = [] {
            auto d = floatable();
            d.data.layers[0].planes.resize(3, d.data.layers[0].planes[0]);
            d.data.layers[0].planes[1].common.flags[2] = 0;
            d.begin_floating_selection_move(label);
            d.begin_floating_selection_move(label);
            d.undo();
            return d;
        };
        sweep(
            planes_deletable, [](auto& d) { d.delete_selected_planes(label); },
            [](auto& d) {
                check(
                    d.data.layers[0].planes.size() == 1 && !d.has_floating_selection() && !d.can_redo(),
                    "compound delete publishes both children and truncates old redo only after preparing all allocations");
            });
        const auto planes_deleted = [&] {
            auto d = planes_deletable();
            d.delete_selected_planes(label);
            return d;
        };
        sweep(
            planes_deleted, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.data.layers[0].planes.size() == 3 && d.has_floating_selection(),
                      "compound Undo allocation failures cannot publish only the plane restoration child");
            });
        sweep(
            [&] {
                auto d = planes_deleted();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.data.layers[0].planes.size() == 1 && !d.has_floating_selection(),
                      "compound Redo allocation failures cannot publish only the floating settlement child");
            });
        const auto foreign_planes_deletable = [] {
            auto d = retas::Document(retas::make_document(8, 8));
            auto& owner = d.data.layers[0];
            owner.planes.push_back(owner.planes[0]);
            owner.current_plane = 1;
            owner.planes[0].common.flags[2] = 0;
            owner.planes[1].common.flags[2] = 1;
            owner.planes[0].raster->set_pixel(0, 0, blue);
            owner.planes[1].raster->set_pixel(0, 0, red);
            d.paste_foreign_floating(foreign_payload(), label);
            return d;
        };
        {
            auto d = foreign_planes_deletable();
            const auto generation = d.state_generation();
            check(d.can_delete_selected_planes() && d.delete_selected_planes(label),
                  "Delete Plane remains executable while foreign floating needs structural finalization");
            check(d.state_generation() == generation + 1 && !d.has_floating_selection() && d.data.layers.size() == 2 &&
                      d.data.layers[0].planes.size() == 1 && d.data.layers[0].planes[0].raster->pixel(0, 0) == blue &&
                      d.data.layers[1].planes.size() == 1 && d.data.layers[1].planes[0].raster->pixel(0, 0) == red,
                  "foreign finalization and deletion publish together and delete only the captured old-owner plane");
            const auto finalized = retas::encode_cel(d.data);
            d.undo();
            check(d.data.layers.size() == 1 && d.data.layers[0].planes.size() == 2 && d.has_floating_selection() &&
                      d.data.layers[0].planes[1].raster->pixel(0, 0) == red && !d.floating_selection()->sources,
                  "one Delete Plane Undo restores the old plane and foreign receiver while removing pasted layers");
            d.redo();
            check(retas::encode_cel(d.data) == finalized && !d.has_floating_selection(),
                  "Delete Plane compound Redo restores exactly the finalized topology and pixels");
        }
        sweep(
            foreign_planes_deletable, [](auto& d) { d.delete_selected_planes(label); },
            [](auto& d) {
                check(d.data.layers.size() == 2 && d.data.layers[0].planes.size() == 1 && !d.has_floating_selection(),
                      "foreign-finalize plus plane-delete allocation failures cannot publish a partial compound");
            });
        const auto foreign_planes_deleted = [&] {
            auto d = foreign_planes_deletable();
            d.delete_selected_planes(label);
            return d;
        };
        sweep(
            foreign_planes_deleted, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.data.layers.size() == 1 && d.data.layers[0].planes.size() == 2 && d.has_floating_selection(),
                      "foreign plane-delete Undo is atomic across nested structural children");
            });
        sweep(
            [&] {
                auto d = foreign_planes_deleted();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.data.layers.size() == 2 && d.data.layers[0].planes.size() == 1 && !d.has_floating_selection(),
                      "foreign plane-delete Redo preserves a usable grouped history across allocations");
            });
        const auto copy_plane = [](auto& d) { d.copy_current_plane(label); };
        const auto plane_copyable = [] {
            auto d = floatable();
            d.data.layers[0].family = 0x10020000;
            return d;
        };
        sweep(plane_copyable, copy_plane, [](auto& d) {
            check(d.data.layers[0].planes.size() == 2 && d.can_undo(),
                  "plane copy publishes one existence item after all allocations");
        });
        const auto plane_copied = [&] {
            auto d = plane_copyable();
            d.begin_floating_selection_move(label);
            copy_plane(d);
            return d;
        };
        sweep(
            plane_copied, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.data.layers[0].planes.size() == 1 && d.has_floating_selection(),
                      "AddPlane Undo allocation sweep keeps pending floating content");
            });
        sweep(
            [&] {
                auto d = plane_copied();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.data.layers[0].planes.size() == 2 && d.has_floating_selection(),
                      "AddPlane Redo allocation sweep retains original floating sources");
            });
        const auto deletable = [] {
            auto d = selectable();
            d.data.layers.resize(4, d.data.layers[0]);
            d.data.layers[0].common.flags[2] = 1;
            d.data.layers[1].common.flags[2] = 0;
            d.data.layers[2].common.flags[2] = 1;
            d.data.layers[3].common.flags[2] = 0;
            return d;
        };
        sweep(
            deletable, [](auto& d) { d.delete_selected_layers(label); },
            [](auto& d) {
                check(d.data.layers.size() == 2 && d.can_undo(),
                      "group Delete commits after preparing ownership history");
            });
        const auto layers_deleted = [&] {
            auto d = deletable();
            d.delete_selected_layers(label);
            return d;
        };
        sweep(
            layers_deleted, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.data.layers.size() == 4 && d.can_redo(),
                      "group Delete Undo allocation sweep restores all objects");
            });
        sweep(
            [&] {
                auto d = layers_deleted();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.data.layers.size() == 2 && d.can_undo(),
                      "group Delete Redo allocation sweep retains detached ownership");
            });
        {
            auto d = fresh();
            auto& plane = *d.data.active_plane();
            plane.family = 0x11210001;
            plane.common.depth = 1;
            plane.raster->depth = 1;
            plane.common.flags[4] = 1;
            plane.common.color = 0xffff00000000ffffull;
            auto bits = std::make_shared<retas::Bytes>(8192, 0);
            (*bits)[0] = 128;
            plane.raster->tiles[{0, 0}] = bits;
            const auto before = d.data.composite();
            auto p = d.plane_properties(0, 0);
            p.color = 0xffffffff00000000ull;
            d.set_plane_properties(0, 0, p, label);
            check(d.data.composite().pixel(0, 0) == blue && before.pixel(0, 0) == red,
                  "fixed plane color changes rendered one-bit line color without changing raster bits");
            d.undo();
            check(d.data.composite().same_pixels(before) && plane.raster->tiles.at({0, 0}) == bits,
                  "color Undo restores rendering and retains raster storage");
        }
        {
            retas::Plane plane;
            plane.family = 0x40000010;
            for (auto kind : {0u, 1u, 2u, 4u, 8u, 0x10u, 0x20u, 0x40u, 0x80u, 0x100u, 0x200u, 0x1000u, 0x2000u, 0x4000u,
                              0x8000u, 0xdeadbeefu}) {
                retas::Writer wrapper;
                wrapper.u32(kind);
                if (kind)
                    wrapper.section(retas::Bytes{0x12, 0x34});
                wrapper.raw(retas::Bytes{0x91, 0x82});
                plane.specific = wrapper.data;
                check(retas::archived_adjust_filter_kind(plane) == kind && plane.specific == wrapper.data,
                      "Adjust type inspection retains known, null and unknown wrappers with bounded suffixes");
            }
            for (auto malformed : {retas::Bytes{}, retas::Bytes{0, 0, 0}, retas::Bytes{0, 0, 0, 1},
                                   retas::Bytes{0, 0, 0, 1, 0xff, 0xff, 0xff, 0xff}}) {
                plane.specific = malformed;
                check(!retas::archived_adjust_filter_kind(plane) && plane.specific == malformed,
                      "truncated Adjust wrappers return no type without changing bytes");
            }
            plane.specific = {0, 0, 0, 1, 0, 0, 0, 0};
            plane.opaque = true;
            check(!retas::archived_adjust_filter_kind(plane), "opaque objects do not expose an invented Adjust helper");
        }
        for (auto family : {0x21110001u, 0x21120001u, 0x24100001u, 0x22100001u, 0x22100002u, 0x40000002u, 0x40000010u,
                            0x40000004u, 0x40000080u, 0x40001008u, 0x40002008u}) {
            auto data = retas::make_document(1, 1);
            auto& p = data.layers[0].planes[0];
            p.raster.reset();
            p.family = family;
            p.common.flags[4] = 1;
            p.specific = {0, 0, 0, 0, 0x91, 0x72};
            p.suffix = {0xf1, 0xe2};
            p.common.suffix = {0x81, 0x92};
            auto d = retas::Document(retas::decode_cel(retas::encode_cel(data)));
            const auto before = d.plane_properties(0, 0);
            check(d.can_edit_current_plane_properties(),
                  "parsed non-line-propagating families expose common properties without requiring a raster");
            auto next = before;
            next.name = retas::ascii("non-raster retained payload");
            next.color = 0xffff000000000000ull;
            d.set_plane_properties(0, 0, next, label);
            auto encoded = retas::decode_cel(retas::encode_cel(d.data));
            const auto& result = encoded.layers[0].planes[0];
            check(result.common.name == next.name && result.common.color == next.color &&
                      result.specific == p.specific && result.suffix == p.suffix &&
                      result.common.suffix == p.common.suffix,
                  "non-raster property CEL save preserves exact specific and unknown suffix bytes");
            d.undo();
            check(d.plane_properties(0, 0).color == before.color && d.plane_properties(0, 0).name == next.name &&
                      d.data.active_plane()->specific == p.specific,
                  "non-raster property Undo swaps color and leaves payload and prior name edit intact");
            d.redo();
            check(d.plane_properties(0, 0) == next && d.data.active_plane()->specific == p.specific,
                  "non-raster property Redo preserves specific payload");
        }
        for (auto family : {0x21210001u, 0x21220001u, 0x40000001u}) {
            auto d = fresh();
            d.data.active_plane()->family = family;
            d.data.active_plane()->raster.reset();
            check(!d.can_edit_current_plane_properties(),
                  "line-propagating families remain outside scalar-only property editing");
            auto next = d.plane_properties(0, 0);
            next.name = retas::ascii("blocked vector line");
            bool rejected = false;
            try {
                d.set_plane_properties(0, 0, next, label);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && !d.modified() && !d.can_undo(),
                  "unsupported vector line property cannot partially mutate name or history");
        }
        for (auto family : {0x21210001u, 0x21220001u, 0x40000001u}) {
            auto d = vector_document(family);
            const auto original = d.data.layers[1].specific;
            const auto generation = d.state_generation();
            const auto selected = selection(d.data);
            check(d.can_edit_current_plane_properties(), "validated vector-line and ruler owners expose Property");
            vector_property(d);
            const auto accepted = d.plane_properties(1, 0);
            check(vector_line_color(d.data) == vector_after && accepted.color == vector_after && d.modified() &&
                      d.state_generation() == generation + 1 && selection(d.data) == selected,
                  "vector Property publishes raw64 payload, common property, dirty and invalidation together");
            const auto reopened = retas::decode_cel(retas::encode_cel(d.data));
            check(vector_line_color(reopened) == vector_after &&
                      reopened.layers[1].planes[0].common.color == vector_after &&
                      reopened.layers[1].specific == d.data.layers[1].specific,
                  "vector Property persists line and common color across CEL encode/decode");
            const auto stable = d.state_generation();
            check(!d.set_plane_properties(1, 0, accepted, label) && d.state_generation() == stable,
                  "identical vector Property does not publish history or invalidation");
            d.undo();
            check(d.data.layers[1].specific == original && d.plane_properties(1, 0).color == vector_before &&
                      d.plane_properties(1, 0).name == accepted.name && d.modified(),
                  "vector Undo propagates old raw64 while retaining simultaneous name and native sticky dirty");
            d.redo();
            check(vector_line_color(d.data) == vector_after && d.plane_properties(1, 0) == accepted,
                  "vector Redo propagates accepted raw64");
            auto bytes = std::make_shared<const retas::Bytes>(retas::encode_cel(d.data));
            auto baseline = d.data;
            baseline.original = bytes;
            d.mark_saved({}, bytes, std::make_shared<const retas::DocumentData>(std::move(baseline)));
            check(!d.modified() && d.can_save_exact(), "saved vector Property establishes clean exact-raw baseline");
            d.undo();
            check(!d.can_save_exact() && vector_line_color(d.data) == vector_before,
                  "vector Undo invalidates exact-byte eligibility after Save");
            auto empty = vector_document(family, true);
            const auto envelope = empty.data.layers[1].specific;
            vector_property(empty);
            check(empty.data.layers[1].specific == envelope && empty.plane_properties(1, 0).color == vector_after,
                  "empty vector-line owner changes common color without inventing line records");
        }
        {
            auto d = vector_document();
            d.data.layers[1].planes.push_back(d.data.layers[1].planes[0]);
            const auto before = state(d);
            bool rejected = false;
            check(!d.can_edit_current_plane_properties(), "shared vector-line ownership disables Property");
            try {
                vector_property(d);
            } catch (const retas::FormatError&) {
                rejected = true;
            }
            check(rejected && state(d) == before,
                  "shared vector-line ownership rejects without modifying payload, name, history or dirty");
        }
        const auto vector_factory = [] { return vector_document(); };
        const auto vector_changed = [] {
            auto d = vector_document();
            vector_property(d);
            return d;
        };
        sweep(vector_factory, vector_property, [](auto& d) {
            check(vector_line_color(d.data) == vector_after,
                  "vector Property allocation sweep reaches atomic publication");
        });
        sweep(
            vector_changed, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(vector_line_color(d.data) == vector_before,
                      "vector Undo allocation sweep preserves complete history");
            });
        sweep(
            [&] {
                auto d = vector_changed();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(vector_line_color(d.data) == vector_after,
                      "vector Redo allocation sweep preserves complete history");
            });
        const auto vector_pixel_history = [] {
            auto d = vector_document();
            paint_preserving(d, red);
            // Pixel snapshot ownership excludes later live property updates.
            retas::set_vector_plane_line_color(d.data.layers[1], 0, vector_after);
            return d;
        };
        sweep(
            vector_pixel_history, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(vector_line_color(d.data) == vector_after && d.plane_properties(1, 0).color == vector_after &&
                          !pixel(d).a,
                      "pixel Undo retains matching later vector common and payload color");
            });
        const auto vector_floating_history = [] {
            auto d = vector_document();
            d.data.current_layer = 0;
            d.data.layers[0].common.flags[2] = 1;
            d.data.active_plane()->common.flags[2] = 1;
            d.data.active_plane()->raster->set_pixel(0, 0, red);
            d.set_region_selection(retas::full_selection(1, 1));
            d.begin_floating_selection_move(label);
            retas::set_vector_plane_line_color(d.data.layers[1], 0, vector_after);
            return d;
        };
        sweep(
            vector_floating_history, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(vector_line_color(d.data) == vector_after && d.plane_properties(1, 0).color == vector_after &&
                          !d.has_floating_selection(),
                      "floating Undo atomically preserves later vector property payload");
            });
        {
            auto d = vector_document();
            paint_preserving(d, red);
            vector_property(d);
            d.undo();
            d.undo();
            d.redo();
            d.redo();
            check(vector_line_color(d.data) == vector_after && pixel(d) == red,
                  "mixed raster and vector Property history replays independently");
        }
        for (bool color : {false, true}) {
            const auto factory = [] {
                auto d = floatable();
                auto& p = *d.data.active_plane();
                p.family = 0x11210001;
                p.common.flags[4] = 1;
                return d;
            };
            const auto edit = [color](auto& d) {
                auto p = d.plane_properties(0, 0);
                p.name = retas::ascii("long plane property name with allocated storage");
                if (color)
                    p.color = 0xffff111122223333ull;
                d.set_plane_properties(0, 0, std::move(p), label);
            };
            sweep(factory, edit, [](auto& d) {
                check(d.can_undo() && d.modified(), "plane properties publish after allocating history");
            });
            const auto changed = [&] {
                auto d = factory();
                d.begin_floating_selection_move(label);
                edit(d);
                return d;
            };
            sweep(
                changed, [](auto& d) { d.undo(); },
                [](auto& d) { check(d.has_floating_selection(), "plane property Undo preserves floating content"); });
            sweep(
                [&] {
                    auto d = changed();
                    d.undo();
                    return d;
                },
                [](auto& d) { d.redo(); },
                [](auto& d) { check(d.has_floating_selection(), "plane property Redo preserves floating content"); });
            auto d = factory();
            const auto before = d.plane_properties(0, 0);
            edit(d);
            const auto after = d.plane_properties(0, 0);
            d.undo();
            check(d.plane_properties(0, 0).color == before.color &&
                      d.plane_properties(0, 0).name == (color ? after.name : before.name) && !d.can_undo(),
                  "plane property reuses one history item and color supersedes name");
            d.redo();
            check(d.plane_properties(0, 0) == after, "plane property Redo swaps the last changed field");
            const auto generation = d.state_generation();
            check(!d.set_plane_properties(0, 0, after, label) && d.state_generation() == generation,
                  "unchanged plane property leaves history untouched");
            auto encoded = retas::decode_cel(retas::encode_cel(d.data));
            check(encoded.layers[0].planes[0].common.name == after.name &&
                      encoded.layers[0].planes[0].common.color == after.color,
                  "plane properties persist through CEL");
        }
        {
            auto d = floatable();
            d.data.active_plane()->family = 0x11210001;
            d.data.active_plane()->common.flags[4] = 1;
            d.begin_floating_selection_move(label);
            const auto payload = d.floating_selection();
            const auto old = d.plane_properties(0, 0);
            auto changed = old;
            changed.name = retas::ascii("renamed floating source");
            changed.color = 0xffff111122223333ull;
            d.set_plane_properties(0, 0, changed, label);
            check(d.floating_selection() == payload,
                  "property application leaves exact floating payload and source binding live");
            d.undo();
            d.undo();
            check(d.plane_properties(0, 0).name == changed.name && d.plane_properties(0, 0).color == old.color &&
                      pixel(d) == red,
                  "undo of an older floating cut preserves the name omitted by property history");
            d.redo();
            d.redo();
            check(d.plane_properties(0, 0) == changed && d.has_floating_selection(),
                  "floating and property Redo preserve independent contents");
        }
        for (bool color : {false, true}) {
            auto d = floatable();
            d.data.active_plane()->family = 0x11210001;
            d.data.active_plane()->common.flags[4] = 1;
            auto layer = d.data.layers[0];
            d.insert_layer(1, layer, label);
            d.insert_layer(2, layer, label);
            d.mark_saved({}, {});
            auto p = d.plane_properties(0, 0);
            p.name = retas::ascii("dirty ownership");
            if (color)
                p.color = 0xffff111122223333ull;
            d.set_plane_properties(0, 0, p, label);
            d.undo();
            d.undo();
            check(d.modified() == color,
                  "plane color pushes twice while name alone pushes once and property replay does not pop");
            d.undo();
            check(!d.modified(), "bounded AddLayer replay consumes the remaining shared property dirty count");
        }
        for (int field = 0; field < 3; ++field) {
            const auto edit = [field](retas::Document& d) {
                auto p = d.layer_properties(0);
                p.name = retas::ascii("long property name that requires a real heap allocation");
                if (field > 0)
                    p.opacity = 37;
                if (field > 1)
                    p.opacity_mode = 2;
                d.set_layer_properties(0, std::move(p), label);
            };
            sweep(floatable, edit, [](auto& d) {
                check(d.can_undo() && d.modified(), "property allocation sweep reaches a committed edit");
            });
            const auto changed = [&] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                edit(d);
                return d;
            };
            sweep(
                changed, [](auto& d) { d.undo(); },
                [](auto& d) {
                    check(d.can_redo() && d.has_floating_selection(),
                          "property undo allocation sweep keeps the floater");
                });
            sweep(
                [&] {
                    auto d = changed();
                    d.undo();
                    return d;
                },
                [](auto& d) { d.redo(); },
                [](auto& d) {
                    check(d.can_undo() && d.has_floating_selection(),
                          "property redo allocation sweep keeps the floater");
                });
        }
        // Direct live-edit callers must still own their rollback snapshot if
        // commit cannot create a history record.
        int commit_failures = 0;
        for (long allocation = 0; allocation < 32; ++allocation) {
            auto document = fresh();
            auto rollback = document.data;
            document.data.active_plane()->raster->set_pixel(0, 0, red);
            const auto entry = state(document);
            try {
                fail_after = allocation;
                document.commit(std::move(rollback), label);
                fail_after = -1;
            } catch (const std::bad_alloc&) {
                fail_after = -1;
                ++commit_failures;
                check(state(document) == entry, "failed commit does not publish history or change the live edit");
                check(rollback.active_plane() && rollback.active_plane()->raster->pixel(0, 0).a == 0,
                      "failed commit preserves the caller's rollback snapshot");
                document.data = std::move(rollback);
                check(!pixel(document).a && !document.modified(), "caller can roll back a failed live commit");
                continue;
            }
            check(commit_failures >= 2, "commit tests both label allocation and initial history vector growth");
            check(document.modified() && document.can_undo(), "successful commit publishes history");
            document.undo();
            check(!pixel(document).a && !document.modified(), "successful commit keeps the exact original snapshot");
            break;
        }

        int mask_copy_failures{};
        for (long allocation = 0; allocation < 4; ++allocation) {
            retas::BinaryMask source(520, 270);
            source.materialize_block(2, 1);
            source.set(256, 255);
            retas::BinaryMask target(8, 8);
            target.materialize_block(0, 0);
            try {
                fail_after = allocation;
                target = source;
                fail_after = -1;
            } catch (const std::bad_alloc&) {
                fail_after = -1;
                ++mask_copy_failures;
                check(target.width() == 8 && target.height() == 8 && target.block_present(0, 0) &&
                          target.extent({0, 0, 8, 8}) == retas::Rect{},
                      "failed mask copy preserves dimensions, logical bits and present-zero topology together");
                continue;
            }
            check(target.width() == 520 && target.height() == 270 && target.block_present(2, 1) &&
                      target.test(256, 255),
                  "successful mask copy publishes both storage domains");
            break;
        }
        check(mask_copy_failures == 2, "mask copy assignment covers failure of both independent vector allocations");

        sweep(
            [] {
                auto d = fresh();
                paint(d, red);
                d.undo();
                return d;
            },
            [](auto& d) { paint(d, blue); },
            [](auto& d) {
                check(pixel(d) == blue && d.modified() && !d.can_redo(),
                      "successful transaction alone clears the redo branch");
                d.undo();
                check(!pixel(d).a, "new transaction retains pre-edit pixels");
            });
        sweep(
            [] {
                auto d = fresh();
                paint(d, red);
                paint(d, blue);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(pixel(d) == red && d.can_redo(), "successful undo moves one complete revision");
                d.redo();
                check(pixel(d) == blue, "undo retains a usable redo entry");
            });
        sweep(
            [] {
                auto d = fresh();
                paint(d, red);
                paint(d, blue);
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(pixel(d) == blue && !d.can_redo(), "successful redo restores the next revision");
                d.undo();
                check(pixel(d) == red, "redo retains a usable undo entry");
            });
        sweep(
            [] {
                auto d = fresh();
                d.set_history_limit(100);
                for (unsigned i = 1; i <= 100; ++i)
                    paint(d, retas::Pixel::rgba8(i, 0, 0));
                return d;
            },
            [](auto& d) { paint(d, blue); },
            [](auto& d) {
                int depth = 0;
                while (d.can_undo()) {
                    d.undo();
                    ++depth;
                }
                check(depth == 100 && pixel(d) == retas::Pixel::rgba8(1, 0, 0),
                      "history limit trims the oldest entry only after successful commit");
            });

        sweep(
            [] {
                auto d = fresh();
                paint(d, red);
                d.undo();
                return d;
            },
            [](auto& d) { d.select_region(retas::full_selection(1, 1), label); },
            [](auto& d) {
                check(!d.modified() && d.can_undo() && !d.can_redo(),
                      "admitted selection atomically replaces redo without content dirty");
                d.undo();
                check(!d.region_selection.active(), "selection history retains its original runtime snapshot");
            });
        sweep(
            [] {
                auto d = fresh();
                d.select_region(retas::full_selection(1, 1), label);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(!d.region_selection.active() && d.can_redo() && !d.modified(),
                      "selection undo publishes mask/state and history atomically");
                d.redo();
                check(d.region_selection.state == retas::SelectionLayerState::FullPlane,
                      "failed undo cannot lose its lazy opposite snapshot");
            });
        sweep(
            [] {
                auto d = fresh();
                d.select_region(retas::full_selection(1, 1), label);
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.region_selection.state == retas::SelectionLayerState::FullPlane && !d.modified(),
                      "selection redo atomically restores full state without dirtying content");
            });

        sweep([] { return floatable(); }, [](auto& d) { d.begin_floating_selection_move(label); },
              [](auto& d) {
                  check(d.has_floating_selection() && d.modified() && !pixel(d).a,
                        "floating begin publishes source cut, runtime and grouped history atomically");
                  d.undo();
                  check(!d.has_floating_selection() && pixel(d) == red && d.modified(),
                        "floating creation undo restores source while retaining concrete raster dirty state");
              });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                d.move_floating_selection(1, 0);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(!d.has_floating_selection() && pixel(d) == red && d.can_redo(),
                      "floating creation undo succeeds after allocation failures without losing pixels");
                d.redo();
                check(d.has_floating_selection() && d.floating_selection()->delta == std::array<int, 2>{1, 0} &&
                          d.floating_selection()->same_document_source,
                      "floating redo retains its lazy opposite payload, coordinates and sticky provenance");
            });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                d.move_floating_selection(1, 0);
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.has_floating_selection() && !pixel(d).a &&
                          d.floating_selection()->delta == std::array<int, 2>{1, 0},
                      "floating creation redo publishes its source cut and full history subset atomically");
            });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                return d;
            },
            [](auto& d) { d.begin_floating_selection_move(label); },
            [](auto& d) {
                const auto content = d.floating_selection()->layers;
                d.move_floating_selection(1, 0);
                d.undo();
                check(d.has_floating_selection() && d.floating_selection()->layers == content &&
                          d.floating_selection()->delta == std::array<int, 2>{},
                      "offset-only begin does not recapture or replace the pending payload");
            });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                return d;
            },
            [](auto& d) { d.move_floating_selection(1, 0); },
            [](auto& d) {
                check(d.floating_selection()->delta == std::array<int, 2>{1, 0} && d.region_selection.origin[0] == 1 &&
                          d.region_selection.carrier_size == std::array<int, 2>{3, 3},
                      "live floating move publishes disjoint-carrier geometry and payload offset together");
            });
        const auto clean_inserted = []() {
            auto d = fresh();
            d.insert_layer(0, retas::make_document(1, 1).layers[0], label);
            return d;
        };
        sweep(
            fresh, [](auto& d) { d.insert_layer(0, retas::make_document(1, 1).layers[0], label); },
            [](auto& d) {
                check(d.modified(), "clean insertion publishes its shared document dirty counter atomically");
            });
        sweep(
            clean_inserted, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(!d.modified(), "failed insertion undo does not consume the document dirty counter early");
            });
        sweep(
            [&] {
                auto d = clean_inserted();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) { check(d.modified(), "insertion redo publishes one shared dirty contribution"); });
        const auto inserted = []() {
            auto d = floatable();
            d.begin_floating_selection_move(label);
            d.insert_layer(0, retas::make_document(1, 1).layers[0], label);
            return d;
        };
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                return d;
            },
            [](auto& d) { d.insert_layer(0, retas::make_document(1, 1).layers[0], label); },
            [](auto& d) {
                check(d.has_floating_selection() && d.floating_selection()->sources->at(0).layer == 1,
                      "insertion and source remapping publish after all allocations");
            });
        sweep(
            inserted, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.data.layers.size() == 1 && d.floating_selection()->sources->at(0).layer == 0,
                      "insertion undo retains correct sources under allocation faults");
            });
        sweep(
            [&] {
                auto d = inserted();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.data.layers.size() == 2 && d.floating_selection()->sources->at(0).layer == 1,
                      "insertion redo is allocation atomic");
            });
        const auto ordered = [](bool planes) {
            auto d = floatable();
            d.data.layers[0].planes.push_back(d.data.layers[0].planes[0]);
            d.data.layers[0].planes[1].common.flags[2] = 0;
            d.data.layers.push_back(d.data.layers[0]);
            d.data.layers[1].common.flags[2] = 0;
            d.begin_floating_selection_move(label);
            if (planes)
                d.order_planes(0, {1, 0}, label);
            else
                d.order_layers({1, 0}, label);
            return d;
        };
        for (bool planes : {false, true}) {
            sweep(
                [&] {
                    auto d = ordered(planes);
                    d.undo();
                    return d;
                },
                [&](auto& d) {
                    if (planes)
                        d.move_selected_planes(0, 2, label);
                    else
                        d.move_selected_layers(2, label);
                },
                [](auto& d) {
                    check(d.has_floating_selection(),
                          "stable-group permutation allocation is admitted before moving floating sources");
                });
            sweep(
                [&] {
                    auto d = ordered(planes);
                    d.undo();
                    return d;
                },
                [&](auto& d) {
                    if (planes)
                        d.order_planes(0, {1, 0}, label);
                    else
                        d.order_layers({1, 0}, label);
                },
                [](auto& d) { check(d.has_floating_selection(), "order allocation preflight retains live content"); });
            sweep([&] { return ordered(planes); }, [](auto& d) { d.undo(); },
                  [](auto& d) { check(d.has_floating_selection(), "order undo is allocation atomic"); });
            sweep(
                [&] {
                    auto d = ordered(planes);
                    d.undo();
                    return d;
                },
                [](auto& d) { d.redo(); },
                [](auto& d) { check(d.has_floating_selection(), "order redo is allocation atomic"); });
        }
        const retas::Document::FloatingPreviewValidator preview =
            [](const retas::DocumentData& data, std::shared_ptr<const retas::FloatingSelection> floating) {
                const auto helper = retas::prepare_floating_preview(data, *floating);
                const auto image = retas::PreviewScene(data, floating.get(), helper).render({0, 0, 1, 1});
                if (image.pixels().size() != 1)
                    throw std::logic_error("unexpected preview geometry");
            };
        sweep([] { return floatable(); }, [&](auto& d) { d.begin_floating_selection_move(label, preview); },
              [](auto& d) {
                  check(d.has_floating_selection() && !pixel(d).a,
                        "capture plus actual helper/cache preflight publishes only after every allocation succeeds");
              });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                return d;
            },
            [&](auto& d) { d.begin_floating_selection_move(label, preview); },
            [](auto& d) {
                d.undo();
                check(d.has_floating_selection(),
                      "offset-only begin reserves history only after helper/cache preflight succeeds");
            });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                return d;
            },
            [&](auto& d) { d.move_floating_selection(1, 0, preview); },
            [](auto& d) {
                check(d.floating_selection()->delta == std::array<int, 2>{1, 0},
                      "delta and selection wait for successful helper/cache preview allocation");
            });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                d.begin_floating_selection_move(label);
                d.move_floating_selection(1, 0);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.has_floating_selection() && d.floating_selection()->delta == std::array<int, 2>{},
                      "offset undo remains atomic when selection replay or floating snapshot allocation fails");
            });

        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                d.move_floating_selection(-1, 0);
                return d;
            },
            [](auto& d) { d.finalize_floating_selection(label); },
            [](auto& d) {
                check(!d.has_floating_selection() && d.data.layers[0].common.x == -256 &&
                          d.data.active_plane()->raster->pixel(255, 0) == red,
                      "finalization publishes expansion, pixels and mode1 history atomically");
            });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                d.finalize_floating_selection(label);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.has_floating_selection() && !d.data.active_plane()->raster->pixel(0, 0).a,
                      "mode1 undo publishes payload and restored destination together");
            });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                d.finalize_floating_selection(label);
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(!d.has_floating_selection() && d.data.active_plane()->raster->pixel(0, 0) == red,
                      "mode1 redo remains atomic on allocation failure");
            });
        const auto source_cut = [](retas::Document& d) {
            auto capture = retas::prepare_floating_capture(d.data, d.region_selection);
            d.cut_selection(std::move(capture.remainder), label);
        };
        sweep([] { return floatable(); }, source_cut,
              [](auto& d) {
                  check(!d.region_selection.active() && !pixel(d).a,
                        "selection CUT publishes source removal and selection clear together");
              });
        sweep(
            [&] {
                auto d = floatable();
                source_cut(d);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.region_selection.active() && pixel(d) == red && !d.can_undo(),
                      "one CUT undo restores source and selection atomically");
            });
        sweep(
            [&] {
                auto d = floatable();
                source_cut(d);
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(!d.region_selection.active() && !pixel(d).a && !d.can_redo(),
                      "one CUT redo clears source and selection atomically");
            });
        sweep([] { return floatable(); }, [](auto& d) { d.cut_selection({}, label); },
              [](auto& d) {
                  check(!d.region_selection.active() && pixel(d) == red && !d.modified(),
                        "selection-only CUT leaves source and content dirtiness intact");
              });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                d.move_floating_selection(1, 0);
                return d;
            },
            [](auto& d) { d.discard_floating_selection(label); },
            [](auto& d) {
                check(!d.has_floating_selection() && !pixel(d).a,
                      "clipboard discard publishes mode1 history without writing payload back");
            });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                d.move_floating_selection(1, 0);
                d.discard_floating_selection(label);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.has_floating_selection() && d.floating_selection()->delta == std::array<int, 2>{1, 0} &&
                          !pixel(d).a,
                      "discard undo restores live moved payload atomically");
            });
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                d.move_floating_selection(1, 0);
                d.discard_floating_selection(label);
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(!d.has_floating_selection() && !pixel(d).a,
                      "discard redo preserves source remainder on allocation failure");
            });
        {
            auto d = pasted_document();
            check(d.data.layers.size() == 1 && d.has_floating_selection() && !d.floating_selection()->sources &&
                      !d.floating_selection()->same_document_source &&
                      d.region_selection.bounds == retas::Rect{0, 0, 2, 2} && !pixel(d).a,
                  "foreign Paste creates only selection and a source-map-free live payload");
            d.undo();
            check(!d.has_floating_selection() && !d.region_selection.active() && !d.can_undo() && !d.modified(),
                  "foreign Paste is one reversible selection/capture group without content dirty");
            d.redo();
            retas::validate_foreign_floating(d.data, *d.floating_selection());
            check(d.floating_selection()->capture_frame == retas::Rect{0, 0, 2, 2},
                  "foreign Redo retains capture frame as runtime validation side information");
            d.begin_floating_selection_move(label);
            d.move_floating_selection(3, 4);
            d.finalize_floating_selection(label);
            check(d.data.layers.size() == 2 && !d.has_floating_selection() && d.data.layers[1].common.x == 3 &&
                      d.data.layers[1].common.y == 4 && d.data.layers[1].planes[0].raster->pixel(0, 0) == red &&
                      d.data.layers[1].planes[0].raster->depth == 64,
                  "foreign finalization appends translated typed layers with their real64bit payload");
            const auto raw = retas::encode_cel(d.data);
            const auto reopened = retas::decode_cel(raw);
            check(reopened.layers.size() == 2 && reopened.layers[1].common.x == 3 && reopened.layers[1].common.y == 4 &&
                      reopened.layers[1].planes[0].raster->same_pixels(*d.data.layers[1].planes[0].raster),
                  "foreign finalized topology and pixels survive CEL encode/decode");
            d.undo();
            check(d.data.layers.size() == 1 && d.has_floating_selection() &&
                      d.floating_selection()->delta == std::array<int, 2>{3, 4},
                  "finalization Undo restores foreign mode1 then removes AddLayer children");
            retas::validate_foreign_floating(d.data, *d.floating_selection());
            d.redo();
            check(d.data.layers.size() == 2 && !d.has_floating_selection(),
                  "foreign finalization Redo inserts AddLayer children before clearing live mode1");
        }
        {
            auto exported = foreign_payload();
            auto layers = std::make_shared<std::vector<retas::Layer>>(*exported.layers);
            layers->front().common.flags[1] = 0;
            exported.layers = layers;
            auto d = retas::Document(retas::make_document(8, 8));
            d.paste_foreign_floating(exported, label);
            d.finalize_floating_selection(label);
            check(d.data.layers.back().common.flags[1] == 1 && d.data.composite_pixel(0, 0) == red,
                  "foreign hidden-source layer becomes visible on its first typed AddLayer publication");
            const auto finalized = retas::encode_cel(d.data);
            const auto rendered = d.data.composite();
            d.undo();
            check(
                d.data.layers.size() == 1 && d.has_floating_selection() &&
                    d.floating_selection()->layers->front().common.flags[1] == 0,
                "foreign finalization Undo retains the original hidden payload while removing its visible inserted layer");
            d.redo();
            check(
                retas::encode_cel(d.data) == finalized && d.data.composite().same_pixels(rendered),
                "hidden-source foreign finalization and Redo have identical serialized visibility and rendered pixels");
        }
        {
            auto d = pasted_document();
            d.paste_foreign_floating(foreign_payload(), label);
            check(d.data.layers.size() == 2 && d.has_floating_selection(),
                  "a repeated Paste first settles the previous foreign payload");
            d.undo();
            check(d.data.layers.size() == 1 && d.has_floating_selection() && !d.floating_selection()->sources,
                  "one Undo reverses prior finalization and the replacement Paste together");
            d.redo();
            check(d.data.layers.size() == 2 && d.has_floating_selection(),
                  "repeated Paste grouped replay restores both topology and receiver");
            d.discard_floating_selection(label);
            d.undo();
            retas::validate_foreign_floating(d.data, *d.floating_selection());
            check(d.data.layers.size() == 2,
                  "discard of a foreign payload has no hidden pixel snapshot or layer insertion");
        }
        {
            auto d = floatable();
            d.begin_floating_selection_move(label);
            d.paste_foreign_floating(foreign_payload(), label);
            d.undo();
            check(d.has_floating_selection() && d.floating_selection()->same_document_source &&
                      d.floating_selection()->sources && !pixel(d).a,
                  "undo Paste over local floating restores the original local provenance and source cut");
            retas::validate_local_floating(d.data, *d.floating_selection());
            d.redo();
            check(!d.floating_selection()->same_document_source && !d.floating_selection()->sources && pixel(d) == red,
                  "redo Paste settles local source and restores only foreign provenance");
        }
        {
            auto d = pasted_document();
            auto layer = retas::make_document(8, 8).layers[0];
            d.insert_layer(0, layer, label);
            d.undo();
            d.redo();
            check(d.data.layers.size() == 2 && !d.floating_selection()->sources,
                  "AddLayer and replay preserve foreign floating without manufacturing a local map");
            d.order_layers({1, 0}, label);
            d.undo();
            retas::validate_foreign_floating(d.data, *d.floating_selection());
            d.select_region(retas::cleared_selection(), label);
            d.undo();
            check(d.data.layers.size() == 2 && d.has_floating_selection() && d.region_selection.active(),
                  "selection replacement groups foreign structural finalization with selection history");
            d.edit_region_selection(label, [](const auto& data, const auto&) {
                if (data.layers.size() != 3)
                    throw std::runtime_error("foreign selection callback saw unmaterialized topology");
                return retas::cleared_selection();
            });
            d.undo();
            check(d.data.layers.size() == 2 && d.has_floating_selection(),
                  "generated selection Undo restores foreign topology and floating as one group");
        }
        {
            auto d = retas::Document(retas::make_document(8, 8));
            d.paste_foreign_floating(foreign_payload(103), label);
            d.finalize_floating_selection(label);
            check(d.data.layers.size() == 104, "large foreign payload publishes all layers");
            d.undo();
            check(d.data.layers.size() == 1 && d.has_floating_selection(),
                  "compound AddLayer history is not truncated by the public100-entry limit");
            d.redo();
            check(d.data.layers.size() == 104 && !d.has_floating_selection(),
                  "large foreign compound Redo restores every typed layer");
        }
        sweep(
            [] {
                auto d = fresh();
                paint(d, blue);
                d.undo();
                return d;
            },
            [](auto& d) { d.paste_foreign_floating(foreign_payload(), label); },
            [](auto& d) {
                check(d.has_floating_selection() && d.can_undo() && !d.can_redo(),
                      "foreign Paste publishes atomically after allocations and truncates redo only on success");
            });
        sweep(
            pasted_document, [](auto& d) { d.undo(); },
            [](auto& d) {
                check(!d.has_floating_selection() && !d.can_undo(),
                      "foreign Paste Undo keeps a usable compound across allocations");
            });
        sweep(
            [] {
                auto d = pasted_document();
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) { check(d.has_floating_selection(), "foreign Paste Redo restores atomically"); });
        sweep(
            pasted_document, [](auto& d) { d.finalize_floating_selection(label); },
            [](auto& d) {
                check(d.data.layers.size() == 2 && !d.has_floating_selection(),
                      "foreign AddLayer plus mode1 finalization is atomic");
            });
        sweep(
            [] {
                auto d = pasted_document();
                d.finalize_floating_selection(label);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.data.layers.size() == 1 && d.has_floating_selection(),
                      "foreign structural Undo is atomic across all child allocations");
            });
        sweep(
            [] {
                auto d = pasted_document();
                d.finalize_floating_selection(label);
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.data.layers.size() == 2 && !d.has_floating_selection(),
                      "foreign structural Redo remains atomic");
            });
        {
            auto d = pasted_document();
            const auto before = state(d);
            bool rejected = false;
            try {
                d.paste_foreign_floating(foreign_payload(), label,
                                         [](const auto&, const auto&) { throw std::runtime_error("preview failed"); });
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            check(rejected && state(d) == before,
                  "Paste preview failure preserves earlier floating, original topology and both history stacks");
            rejected = false;
            try {
                d.paste_foreign_floating(foreign_payload(), label,
                                         [&](const auto&, const auto&) { move_grid(d, 1, 0); });
            } catch (const std::logic_error&) {
                rejected = true;
            }
            check(rejected && d.data.layers.size() == 1 && d.has_floating_selection() &&
                      d.grid.origin == std::array<int, 2>{1, 0},
                  "Paste rejects reentrant publication without reverting the newer edit");
        }
        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                return d;
            },
            [](auto& d) { d.select_region(retas::cleared_selection(), label); },
            [](auto& d) {
                check(!d.has_floating_selection() && !d.region_selection.active() &&
                          d.data.active_plane()->raster->pixel(0, 0) == red,
                      "selection plus materialization publishes one complete compound entry");
            });

        sweep(
            [] {
                auto d = floatable();
                d.begin_floating_selection_move(label);
                return d;
            },
            [](auto& d) {
                d.edit_region_selection(label, [](const retas::DocumentData& data, const retas::RegionSelection&) {
                    if (data.active_plane()->raster->pixel(0, 0) != red)
                        throw std::runtime_error("selection generator saw unsettled content");
                    return retas::cleared_selection();
                });
            },
            [](auto& d) {
                check(
                    !d.has_floating_selection() && !d.region_selection.active() &&
                        d.data.active_plane()->raster->pixel(0, 0) == red,
                    "generated selection and materialization publish atomically after all callback and history allocations");
            });

        auto throwing = fresh();
        paint(throwing, red);
        throwing.undo();
        const auto before = state(throwing);
        try {
            throwing.transact(label, [&](auto& data) {
                data.active_plane()->raster->set_pixel(0, 0, blue);
                throw std::runtime_error("operation failed");
            });
        } catch (const std::runtime_error&) {
        }
        check(state(throwing) == before, "operation exceptions preserve pixels and the redo branch");
        auto selected = selectable();
        paint_preserving(selected, red);
        select_latest(selected, 1);
        auto latest = selection(selected.data);
        selected.undo();
        check(selection(selected.data) == latest && !selected.data.layers[0].planes[0].raster->pixel(0, 0).a,
              "pixel undo preserves current owner, each plane index, and exact layer/plane marker values");
        select_latest(selected, 0);
        latest = selection(selected.data);
        selected.redo();
        check(selection(selected.data) == latest && selected.data.layers[0].planes[0].raster->pixel(0, 0) == red,
              "redo preserves the selection present at replay time rather than the previous undo selection");
        selected.undo();
        check(selection(selected.data) == latest, "selection policy survives both history stacks");
        auto staged = selected;
        auto old_output = selected.data;
        select_latest(selected, 1);
        old_output.layers[0].planes[0].raster->set_pixel(0, 0, blue);
        staged.data = std::move(old_output);
        staged.adopt_current_selection(selected);
        staged.commit(selected.data, label, retas::HistorySelection::PreserveCurrent);
        check(selection(staged.data) == selection(selected.data),
              "committing staged pixels retains the pre-operation live selection");
        select_latest(selected, 0);
        const auto staged_generation = staged.state_generation();
        staged.adopt_current_selection(selected);
        check(selection(staged.data) == selection(selected.data) && staged.state_generation() == staged_generation &&
                  staged.data.layers[0].planes[0].raster->pixel(0, 0) == blue,
              "staged publication adopts newer selection without changing content or history");
        auto direct = selectable();
        auto baseline = direct.data;
        direct.data.layers[0].planes[0].raster->set_pixel(0, 0, red);
        select_latest(direct, 1);
        latest = selection(direct.data);
        direct.commit(std::move(baseline), label, retas::HistorySelection::PreserveCurrent);
        check(selection(direct.data) == latest,
              "live commit does not replace current selection with its older gesture baseline");
        direct.undo();
        check(selection(direct.data) == latest && !direct.data.layers[0].planes[0].raster->pixel(0, 0).a,
              "live commit retains pixel rollback while preserving later selection");
        auto stale_output = direct.data;
        select_latest(direct, 0);
        latest = selection(direct.data);
        stale_output.layers[0].planes[0].raster->set_pixel(0, 0, blue);
        direct.transact(label, [&](auto& data) { data = stale_output; }, retas::HistorySelection::PreserveCurrent);
        check(selection(direct.data) == latest && direct.data.layers[0].planes[0].raster->pixel(0, 0) == blue,
              "synchronous whole-output transaction merges the selection at its entry");
        for (int mutation = 0; mutation < 4; ++mutation) {
            auto invalid = selectable();
            const auto original = state(invalid);
            bool rejected = false;
            try {
                invalid.transact(
                    label,
                    [&](auto& data) {
                        if (mutation == 0)
                            data.layers.pop_back();
                        else if (mutation == 1)
                            data.layers[1].planes.pop_back();
                        else if (mutation == 2)
                            data.layers[1].family = 0x20000200;
                        else
                            data.layers[1].planes[1].opaque = true;
                    },
                    retas::HistorySelection::PreserveCurrent);
            } catch (const std::logic_error&) {
                rejected = true;
            }
            check(rejected && state(invalid) == original,
                  "selection-preserving history rejects structural misuse before publishing or consuming rollback");
        }
        auto structural = selectable();
        const auto original_selection = selection(structural.data);
        structural.transact(label, [](auto& data) {
            data.layers.pop_back();
            data.current_layer = 0;
            data.layers[0].common.flags[2] = 1;
        });
        structural.undo();
        check(structural.data.layers.size() == 2 && selection(structural.data) == original_selection,
              "default structural history restores the captured object collection and its selection");
        sweep(
            [] {
                auto d = selectable();
                paint_preserving(d, red);
                select_latest(d, 1);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(
                    d.data.current_layer == 1 && !d.data.layers[0].planes[0].raster->pixel(0, 0).a,
                    "selection-preserving undo succeeds after allocation failures without resetting the current target");
            });
        sweep(
            [] {
                auto d = selectable();
                paint_preserving(d, red);
                d.undo();
                select_latest(d, 1);
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.data.current_layer == 1 && d.data.layers[0].planes[0].raster->pixel(0, 0) == red,
                      "selection-preserving redo retains current target and usable history after allocation failures");
            });
        sweep(
            [] {
                auto d = selectable();
                paint_preserving(d, red);
                d.undo();
                return d;
            },
            [](auto& d) { move_grid(d, 9, -5); },
            [](auto& d) {
                check(d.grid.origin == std::array<int, 2>{9, -5} && !d.modified() && !d.can_redo(),
                      "Grid commit preserves content token while truncating redo");
            });
        sweep(
            [] {
                auto d = selectable();
                move_grid(d, 9, -5);
                select_latest(d, 1);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.grid.origin == std::array<int, 2>{0, 0} && !d.modified() && d.data.current_layer == 1,
                      "Grid undo preserves pixels and latest selection after allocation failures");
            });
        sweep(
            [] {
                auto d = selectable();
                move_grid(d, 9, -5);
                d.undo();
                select_latest(d, 1);
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.grid.origin == std::array<int, 2>{9, -5} && !d.modified() && d.data.current_layer == 1,
                      "Grid redo preserves pixels and latest selection after allocation failures");
            });
        auto mixed = fresh();
        paint(mixed, red);
        move_grid(mixed, 9, -5);
        paint(mixed, blue);
        mixed.mark_saved({}, std::make_shared<const retas::Bytes>(retas::encode_cel(mixed.data)));
        mixed.grid.enabled = true;
        mixed.grid.spacing = {20, 2, 144};
        mixed.grid.subdivisions = 3;
        mixed.undo();
        check(pixel(mixed) == red && mixed.modified() && mixed.grid.origin == std::array<int, 2>{9, -5},
              "content undo retains live Grid geometry");
        mixed.undo();
        check(pixel(mixed) == red && mixed.modified() && mixed.grid.origin == std::array<int, 2>{0, 0} &&
                  mixed.grid.enabled && mixed.grid.spacing.value == 20 && mixed.grid.subdivisions == 3,
              "Grid undo restores only origin and retains later spacing and enabled state");
        mixed.redo();
        mixed.redo();
        check(pixel(mixed) == blue && !mixed.modified(), "mixed Grid/content redo reaches the saved content token");
        mixed.undo();
        move_grid(mixed, 1, 0);
        check(mixed.modified() && !mixed.can_redo(),
              "Grid branch after content undo cannot collide with a newer saved content token");
        auto exact = fresh();
        const auto saved = std::make_shared<const retas::Bytes>(retas::encode_cel(exact.data));
        move_grid(exact, 5, 7);
        exact.mark_saved({}, saved);
        exact.undo();
        check(!exact.modified() && exact.data.original == saved &&
                  retas::encode_cel(exact.data, retas::SavePolicy::ExactRaw, !exact.modified()) == *saved,
              "Grid undo after Save keeps the newest source bytes and ExactRaw eligibility");
        exact.redo();
        exact.transact(label, [](auto& data) { data.layers.push_back(data.layers[0]); });
        exact.undo();
        check(exact.data.layers.size() == 1 && exact.grid.origin == std::array<int, 2>{5, 7},
              "structural history also preserves runtime Grid state");
        auto settings = fresh();
        paint(settings, red);
        settings.undo();
        const auto before_settings = settings.grid;
        settings.grid.spacing = {2, 1, 144};
        settings.grid.subdivisions = 8;
        settings.commit_grid_settings(before_settings, label);
        check(!settings.can_undo() && settings.can_redo() && !settings.modified() && settings.grid_generation() == 1,
              "spacing-only settings acceptance advances runtime ownership without truncating an existing redo branch");
        settings.redo();
        check(settings.grid.spacing == retas::Length{2, 1, 144} && settings.grid.subdivisions == 8 &&
                  settings.grid_generation() == 1,
              "unrelated content replay keeps accepted non-history Grid settings and their ownership version");
        const auto before_anchor = settings.grid;
        settings.grid.position[0] = {0, 1, 144};
        settings.commit_grid_settings(before_anchor, label);
        check(settings.can_undo() && settings.grid_generation() == 2,
              "equivalent physical origin with a different stored unit still creates Grid settings history");
        settings.undo();
        check(settings.grid.position[0] == retas::Length{0, 2, 144} && settings.grid_generation() == 3 &&
                  settings.grid.spacing == retas::Length{2, 1, 144},
              "settings undo replays a zero cached delta and normalizes units without restoring old spacing");
        const auto unchanged = settings.grid;
        const auto unchanged_generation = settings.state_generation(),
                   unchanged_grid_generation = settings.grid_generation();
        settings.commit_grid_settings(unchanged, label);
        check(settings.state_generation() == unchanged_generation &&
                  settings.grid_generation() == unchanged_grid_generation && settings.can_redo(),
              "unmodified settings acceptance adds neither history nor a runtime ownership revision");
        sweep(
            [] {
                auto d = fresh();
                paint(d, red);
                d.undo();
                return d;
            },
            [](auto& d) {
                const auto before = d.grid;
                try {
                    auto packet = retas::grid_settings(d.grid);
                    packet.position[0] = {2, 2, 144};
                    packet.spacing = {2, 1, 144};
                    retas::set_grid_settings(d.grid, packet, true);
                    d.commit_grid_settings(before, label);
                } catch (...) {
                    d.grid = before;
                    throw;
                }
            },
            [](auto& d) {
                check(
                    d.can_undo() && !d.can_redo() && !d.modified() && d.grid.spacing == retas::Length{2, 1, 144},
                    "settings-origin history publishes atomically after allocation failures without losing the rollback packet or redo branch");
            });
        sweep(
            [] {
                auto d = guided();
                paint(d, red);
                d.undo();
                return d;
            },
            [](auto& d) { create_guide(d); },
            [](auto& d) {
                check(
                    d.guide.records.size() == 3 && d.modified() && !d.can_redo(),
                    "Guide creation publishes a dirty compact item and truncates redo only after allocations succeed");
            });
        sweep(
            [] {
                auto d = guided();
                create_guide(d);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.guide.records.size() == 2 && d.modified() && d.can_redo(),
                      "Guide creation Undo removes its slot but does not clear the native sticky document dirty state");
            });
        sweep(
            [] {
                auto d = guided();
                create_guide(d);
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.guide.records.size() == 3 && d.modified(),
                      "Guide creation Redo restores its record after insertion allocation failures");
            });
        for (const auto mode : {retas::GuideEditMode::Removed, retas::GuideEditMode::Modified}) {
            sweep(
                [] {
                    auto d = guided();
                    paint(d, red);
                    d.undo();
                    return d;
                },
                [&](auto& d) { edit_guide(d, mode); },
                [](auto& d) {
                    check(d.modified() && !d.can_redo(),
                          "Guide edit/removal commit preserves complete rollback and redo on allocation failure");
                });
            sweep(
                [&] {
                    auto d = guided();
                    edit_guide(d, mode);
                    return d;
                },
                [](auto& d) { d.undo(); },
                [](auto& d) {
                    check(
                        d.guide.records.size() == 2 && d.guide.records[0].position == retas::Length{17, 0, 144} &&
                            d.modified(),
                        "Guide edit/removal Undo atomically restores the captured Length while keeping document dirty latched");
                });
            sweep(
                [&] {
                    auto d = guided();
                    edit_guide(d, mode);
                    d.undo();
                    return d;
                },
                [](auto& d) { d.redo(); },
                [](auto& d) {
                    check(d.modified() && !d.can_redo(),
                          "Guide edit/removal Redo retains a usable history item after all allocation failures");
                });
        }
        sweep(
            [] {
                auto d = guided();
                paint(d, red);
                d.undo();
                return d;
            },
            [](auto& d) { move_guide(d); },
            [](auto& d) {
                check(d.guide.origin == std::array<int, 2>{9, -5} && !d.modified() && !d.can_redo(),
                      "whole Guide movement creates non-dirty history independently of single-record editing");
            });
        sweep(
            [] {
                auto d = guided();
                move_guide(d);
                select_latest(d, 1);
                return d;
            },
            [](auto& d) { d.undo(); },
            [](auto& d) {
                check(d.guide.origin == std::array<int, 2>{} && !d.modified() && d.data.current_layer == 1,
                      "Guide move Undo keeps current root selection while atomically replaying cached-point deltas");
            });
        sweep(
            [] {
                auto d = guided();
                move_guide(d);
                d.undo();
                return d;
            },
            [](auto& d) { d.redo(); },
            [](auto& d) {
                check(d.guide.origin == std::array<int, 2>{9, -5} && !d.modified(),
                      "Guide move Redo preserves both stacks across record-copy allocation failures");
            });
        auto lazy = guided();
        create_guide(lazy);
        lazy.guide.records.back() = {{23, 0, 72}, -7, 9};
        lazy.guide.enabled = false;
        const auto captured = lazy.guide.records.back();
        lazy.undo();
        check(lazy.guide.enabled && lazy.guide.records.size() == 2,
              "record history replay enables the Guide support gate");
        lazy.redo();
        check(lazy.guide.records.back() == captured,
              "created Guide captures the full current record at first Undo, not at commit time");
        lazy.guide.records.back().position.value = 99;
        lazy.undo();
        lazy.redo();
        check(lazy.guide.records.back() == captured,
              "subsequent Undo/Redo reuse the first captured opposite-direction record");
        check(lazy.modified(), "Guide create Undo/Redo keeps PushModify latched until an explicit save");
        lazy.mark_saved({}, std::make_shared<const retas::Bytes>(retas::encode_cel(lazy.data)));
        lazy.undo();
        check(!lazy.modified() && lazy.guide.records.size() == 2,
              "Guide Undo after Save changes runtime geometry without setting ordinary dirty again");
        lazy.redo();
        check(!lazy.modified() && lazy.guide.records.back() == captured,
              "Guide Redo after Save also stays clean and preserves the history ring");
        auto modified = guided();
        const auto primary = retas::selected_guides(modified.guide);
        modified.guide.records[0] = {{7, 2, 144}, 0, 0};
        modified.commit_guide_edit(primary, retas::GuideEditMode::Modified, label);
        modified.guide.position[0] = {4, 1, 72};
        modified.grid.spacing.value = 33;
        modified.undo();
        check(modified.guide.records[0] == retas::GuideRecord{{17, 0, 144}, 0, 0} &&
                  modified.guide.position[0] == retas::Length{4, 1, 72} && modified.grid.spacing.value == 33,
              "modify replay restores only Length, preserving current orientation, marker, common origins and Grid");
        modified.redo();
        check(modified.guide.records[0] == retas::GuideRecord{{7, 2, 144}, 0, 0},
              "modify Redo uses captured Length without restoring stale interaction markers");
        auto removed = guided();
        const auto deleted = removed.guide.records[0];
        edit_guide(removed, retas::GuideEditMode::Removed);
        removed.undo();
        check(removed.guide.records[0] == deleted && removed.guide.records[0].marker == 1,
              "removal Undo restores the full primary record, including its captured active marker");
        auto multiple = guided();
        multiple.guide.records[1].marker = 1;
        const auto selected_multiple = retas::selected_guides(multiple.guide);
        multiple.guide.records.clear();
        multiple.commit_guide_edit(selected_multiple, retas::GuideEditMode::Removed, label);
        multiple.undo();
        check(multiple.guide.records ==
                  std::vector<retas::GuideRecord>{selected_multiple[0].record, selected_multiple[1].record},
              "multi-marker removal Undo inserts captured records in index order");
        multiple.redo();
        check(
            multiple.guide.records == std::vector<retas::GuideRecord>{selected_multiple[1].record},
            "native forward deletion keeps original indices and skips the second slot after the first deletion shifts it out of range");
        auto clamped = guided();
        const auto tail = clamped.guide.records.back();
        clamped.guide.records.clear();
        clamped.commit_guide_edit({{7, tail}, {9, deleted}}, retas::GuideEditMode::Removed, label);
        clamped.undo();
        check(clamped.guide.records == std::vector<retas::GuideRecord>{tail, deleted},
              "each saved insertion index clamps independently to the then-current Guide count");
        auto mixed_guide = guided();
        create_guide(mixed_guide);
        move_guide(mixed_guide);
        paint_preserving(mixed_guide, blue);
        const auto live = mixed_guide.guide;
        mixed_guide.mark_saved({}, std::make_shared<const retas::Bytes>(retas::encode_cel(mixed_guide.data)));
        mixed_guide.undo();
        check(mixed_guide.guide == live && mixed_guide.modified(),
              "ordinary pixel Undo preserves all runtime Guide records");
        mixed_guide.undo();
        check(mixed_guide.guide.origin == std::array<int, 2>{} && mixed_guide.modified(),
              "non-dirty Guide move Undo retains the surrounding dirty-token branch");
        mixed_guide.redo();
        mixed_guide.redo();
        check(!mixed_guide.modified() && pixel(mixed_guide) == blue,
              "mixed Guide creation/movement/artwork history returns to the saved token");
        const auto current = guided();
        sweep([] { return fresh(); }, [&](auto& d) { d.adopt_current_runtime(current); },
              [&](auto& d) {
                  check(d.guide == current.guide && d.grid == current.grid && !d.modified() && !d.can_undo(),
                        "staged runtime adoption publishes Guide and Grid together without changing artwork history");
              });
        auto staged_runtime = fresh(), live_runtime = guided();
        const auto live_guide = live_runtime.guide;
        fail_after = 0;
        staged_runtime.swap_runtime(live_runtime);
        std::swap(staged_runtime, live_runtime);
        fail_after = -1;
        check(live_runtime.guide == live_guide,
              "post-write runtime transfer and document publication require no allocation");
        std::cout << checks << " document history allocation checks passed\n";
    } catch (const std::exception& error) {
        fail_after = -1;
        std::cerr << error.what() << '\n';
        return 1;
    }
}
