#include "../src/vector/edit/vector_line_selected_copy.hpp"
// Reuse the actual typed source/target fixtures and independent closed-loop
// CEL literal. The earlier converter suite is compiled, not rerun here.
#define main retained_converter_contracts
#include "vector_line_paint_convert_contracts.cpp"
#undef main
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-variable"
#include "vector_line_color_cut_fixture.hpp"
#pragma clang diagnostic pop

namespace {
vector_line_selection_detail::SelectedPureLineResult selected_apply(Scene& target, Source& input,
                                                                    const vector_probe_detail::Scope& scope,
                                                                    std::stop_token stop = {}, int limit = 0) {
    auto candidate = target;
    auto scratch = input;
    auto& a = candidate.archive;
    auto& owner = candidate.document.layers[0];
    auto& from = scratch.document.layers[0];
    std::uint64_t work{}, storage{}, wire = owner.specific.size(),
                                     nodes = a.base.vertices.size() + a.base.subcurves.size() + a.base.models.size() +
                                             a.base.lines.size() + a.regions.size() + a.loops.size() + a.faces.size(),
                                     refs_count = references(candidate);
    std::uint64_t source_wire = from.specific.size(),
                  source_nodes = scratch.archive.vertices.size() + scratch.archive.scales.size() +
                                 scratch.archive.subcurves.size() + scratch.archive.models.size() +
                                 scratch.archive.crosspoints.size() + scratch.archive.lines.size(),
                  source_refs = 32;
    Editor e(a.base, &a, owner, BorderOwnerTag{}, wire, nodes, refs_count, storage, work, stop);
    Editor source_editor(scratch.archive, nullptr, from, 0, source_wire, source_nodes, source_refs, storage, work,
                         stop);
    vector_boundary_detail::Integrator context(e);
    if (limit == 1)
        storage = std::uint64_t(PTRDIFF_MAX);
    if (limit == 2)
        work = UINT64_MAX;
    if (limit == 3)
        nodes = UINT64_MAX;
    if (limit == 4)
        wire = std::uint64_t(UINT32_MAX);
    if (limit == 5)
        refs_count = UINT64_MAX;
    auto result = vector_line_selection_detail::replace_selected_pure_line(source_editor, 0, scratch.lines.front(),
                                                                           context, 1, scope);
    owner.specific = encode_vector_paint_archive(a);
    from.specific = encode_vector_line_archive(scratch.archive);
    target = std::move(candidate);
    input = std::move(scratch);
    return result;
}
void complete_closed() {
    for (int depth : {32, 64})
        for (unsigned root : {0x21200000u, 0x20800000u})
            for (unsigned ordinary_alias : {0x21210001u, 0x21220001u})
                for (unsigned pure_alias : {0x21110001u, 0x21120001u}) {
                    auto src = source(depth, 0x20000200, ordinary_alias);
                    auto target = destination(depth);
                    target.document.layers[0].family = root;
                    target.document.layers[0].planes[1].family = pure_alias;
                    auto& lc = src.archive.lines[0].value;
                    lc.half_width_bits = 0;
                    lc.archived_bounds = {160, 160, 321, 321};
                    for (auto& m : src.archive.models)
                        for (int i = 0; i < 4; ++i)
                            m.value.scalars[std::size_t(i + 4)] = m.value.scalars[std::size_t(i)];
                    src.document.layers[0].specific = encode_vector_line_archive(src.archive);
                    // The sparse sourceLC11 is above the lowest-free cursor1: its release
                    // does not lower H, nor does later releasing temporaryLC0 (H remains11).
                    auto expected_source = src;
                    expected_source.archive.lines.clear();
                    expected_source.archive.high_water[5] = 11;
                    for (auto& m : expected_source.archive.models)
                        m.value.line = -1;
                    Writer top, lines, plane;
                    std::vector<int> vertices, models;
                    for (auto& v : src.archive.vertices)
                        vertices.push_back(v.index);
                    for (auto& m : src.archive.models)
                        models.push_back(m.index);
                    refs(top, vertices);
                    refs(top, models);
                    refs(lines, {});
                    plane.section(top.data);
                    plane.section(lines.data);
                    expected_source.document.layers[0].planes[0].specific = plane.data;
                    expected_source.document.layers[0].specific = encode_vector_line_archive(expected_source.archive);
                    const auto before = encode_cel(target.document);
                    auto expected = expected_rectangle(depth);
                    expected.document.layers[0].family = root;
                    expected.document.layers[0].planes[1].family = pure_alias;
                    const auto r = selected_apply(target, src, vector_probe_detail::Scope::rectangle({0, 0, 640, 480}));
                    check(r.processed && r.temporary_lines == std::vector<int>{0} && r.source_lines.empty() &&
                              r.destination_lines == std::vector<int>{0},
                          "create1 actual temporary LC converts then soft-retires with physical occurrences retained");
                    check(
                        encode_cel(src.document) == encode_cel(expected_source.document),
                        "complete Temp source matches independent geometry/suffix-retained LC soft-release and sparse-H literal");
                    check(
                        encode_cel(target.document) == encode_cel(expected.document),
                        "full target CEL equals independent closed-boundary conversion literal across actual aliases");
                    const auto wire = encode_cel(target.document);
                    const auto reopened = decode_cel(wire);
                    check(encode_cel(reopened) == wire &&
                              reopened.composite(depth).same_pixels(target.document.composite(depth)),
                          "complete target CEL and full RGBA survive consumer replay");
                    Document history(decode_cel(before));
                    history.commit(history.data, "Selected pure line", HistorySelection::PreserveCurrent);
                    history.data = target.document;
                    history.undo();
                    check(encode_cel(history.data) == before,
                          "selected pure conversion Undo restores all target pools");
                    history.redo();
                    check(encode_cel(history.data) == wire,
                          "selected pure conversion Redo restores complete target CEL");
                }
}
void partial_open() {
    for (int depth : {32, 64})
        for (int direction : {0, 1})
            for (unsigned alias : {0x21110001u, 0x21120001u}) {
                Source src;
                src.document = decode_cel(lcol_oracle::fixture(depth, direction, false));
                src.document.layers[0].family = 0x20000200;
                src.archive = decode_vector_line_archive(src.document.layers[0]);
                src.lines = {0};
                auto target = destination(depth);
                target.document.layers[0].planes[1].family = alias;
                // Feed the independent ASM-derived split literal to the already-validated
                // converter, without calling this bridge or the extraction producer.
                Source selected_literal;
                selected_literal.document = decode_cel(lcol_oracle::fixture(depth, direction, true));
                selected_literal.document.layers[0].family = 0x20000200;
                selected_literal.archive = decode_vector_line_archive(selected_literal.document.layers[0]);
                record(selected_literal.archive.lines, 1).value.color = lcol_oracle::old_color;
                selected_literal.document.layers[0].specific = encode_vector_line_archive(selected_literal.archive);
                selected_literal.lines = {1};
                auto expected_target = target;
                apply(expected_target, selected_literal);
                const auto r = selected_apply(target, src, vector_probe_detail::Scope::rectangle({128, 112, 256, 160}));
                auto expected = decode_cel(lcol_oracle::fixture(depth, direction, true));
                expected.layers[0].family = 0x20000200;
                auto graph = decode_vector_line_archive(expected.layers[0]);
                graph.models[0].value.line = -1;
                std::erase_if(graph.lines, [](const auto& l) { return l.index == 1; });
                // Preserve the literal fixture's existing topology/list suffixes while
                // changing only physical LC membership: its source order is2,0,1.
                auto links = vector_graph_detail::OwnerLists(expected.layers[0].planes[0], nullptr);
                links.lines = {2, 0};
                links.publish(expected.layers[0].planes[0], nullptr);
                expected.layers[0].specific = encode_vector_line_archive(graph);
                check(r.processed && r.source_lines == std::vector<int>({0, 2}) &&
                          r.temporary_lines == std::vector<int>{1},
                      "partial selection retains outside source LC identities and consumes selected occurrence");
                check(
                    encode_cel(src.document) == encode_cel(expected),
                    "partial Temp graph preserves exact split SC/profile/CP/MC/LC/owner/suffix literal after soft cleanup");
                check(src.archive.models.size() == 3 && src.archive.models[0].value.line == -1 &&
                          src.archive.subcurves.size() == 3,
                      "soft cleanup leaves the selected source geometry alive without a second clone or deep erase");
                check(
                    encode_cel(target.document) == encode_cel(expected_target.document) &&
                        target.document.composite(depth).same_pixels(expected_target.document.composite(depth)),
                    "complete target CEL and full RGBA equal conversion of the independent selected MC/profile/CP/selector literal");
                const auto wire = encode_cel(target.document);
                const auto reopened = decode_cel(wire);
                const auto image = reopened.composite(depth);
                check(encode_cel(reopened) == wire && !reopened.has_unrendered_content() && image.pixel(12, 8).a != 0 &&
                          image.pixel(4, 8).a == 0 && image.pixel(24, 8).a == 0,
                      "actual target consumer draws selected center and leaves both outside runs transparent");
                check(image.same_pixels(target.document.composite(depth)),
                      "full selected partial RGBA survives CEL reopen");
            }
}
void rejection_and_noop() {
    for (int n = 0; n < 11; ++n) {
        auto src = source(32, 0x20000200);
        auto target = destination(32);
        const auto input = encode_cel(src.document);
        std::stop_source stop;
        if (n == 0)
            stop.request_stop();
        if (n == 6)
            target.document.layers[0].planes[1].common.resolution = std::numeric_limits<double>::infinity();
        if (n == 7)
            src.document.layers[0].family = 0x22100000;
        if (n == 8)
            target.document.layers[0].planes[1].family = 0x21210001;
        if (n == 9)
            src.archive.lines[0].value.members.push_back(src.archive.lines[0].value.members.front());
        if (n == 10) {
            src.document.layers[0].planes[0].common.resolution = target.document.layers[0].planes[1].common.resolution =
                target.archive.border.common.resolution = std::numeric_limits<double>::infinity();
        }
        const auto source_before = encode_cel(src.document), target_before = encode_cel(target.document);
        bool rejected{};
        try {
            selected_apply(target, src, vector_probe_detail::Scope::rectangle({0, 0, 640, 480}), stop.get_token(),
                           n >= 1 && n <= 5 ? n : 0);
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected && encode_cel(target.document) == target_before && encode_cel(src.document) == source_before,
              "cancel/budget/owner/duplicate failure preserves both externally held candidates");
        (void)input;
    }
    auto src = source(32, 0x20000200);
    auto target = destination(32);
    const auto input = encode_cel(src.document), before = encode_cel(target.document);
    const auto r = selected_apply(target, src, vector_probe_detail::Scope::rectangle({0, 0, 16, 16}));
    check(!r.processed && r.temporary_lines.empty() && encode_cel(src.document) == input &&
              encode_cel(target.document) == before,
          "disjoint native LC query returns without scratch or target allocations");
}
}  // namespace
int main() {
    try {
        complete_closed();
        partial_open();
        rejection_and_noop();
        std::cout << checks << " selected pure Line bridge checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
