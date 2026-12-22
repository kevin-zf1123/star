#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/gray_view.hpp"
#include "retas/layer_plane.hpp"
#include <iostream>
using namespace retas;
namespace {
int checks{};
void check(bool v, const char* why) {
    ++checks;
    if (!v)
        throw std::runtime_error(why);
}
template <class F> void reject(F f) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, "invalid GrayView token rejects");
}
DocumentData source() {
    auto d = make_document(4, 3);
    LayerCreateOptions o;
    o.family = 0x11001000;
    d.layers = {make_layer(d.base, o)};
    d.layers[0].current_plane = 0;
    d.layers[0].planes[0].raster->set_pixel(1, 1, Pixel::rgba8(200, 30, 70));
    d.layers[0].planes[1].raster->set_pixel(2, 1, Pixel::rgba8(20, 210, 60));
    return d;
}
void state() {
    for (int current : {-1, 0, 1, 2})
        for (int line : {0, 1, 256, -1})
            for (int color : {0, 1, 256, -1}) {
                auto d = source();
                d.layers[0].planes.push_back(make_plane(d.layers[0], 0x10000001));
                d.layers[0].current_plane = current;
                d.layers[0].planes[1].common.flags[1] = line;
                d.layers[0].planes[0].common.flags[1] = color;
                d.layers[0].common.flags = {1, 0, 0, 0, 0};
                d.current_layer = -1;
                const auto q = query_gray_view(d);
                const int index = current == 1 ? 0 : 1;
                const bool visible = (index ? line : color) != 0;
                check(q.layer == 0 && q.plane == std::size_t(index) && q.state == (visible ? 5 : 1) &&
                          q.token == ((visible ? 0x200u : 0x100u) | (index ? 1u : 2u)),
                      "native companion query ignores root flags and document current layer");
            }
    auto d = source();
    d.layers.push_back(d.layers[0]);
    d.layers[0].planes.push_back(d.layers[0].planes[1]);
    d.layers[0].planes[1].common.flags[1] = 0;
    d.current_layer = 1;
    Document doc(d);
    const auto q = query_gray_view(doc.data);
    check(q.token == 0x101 && q.plane == 1, "first exact root and first exact companion win");
    const auto suffix = doc.data.layers[0].planes[1].specific;
    const auto pixels = *doc.data.layers[0].planes[1].raster;
    check(doc.execute_gray_view(q.token) && doc.data.layers[0].planes[1].common.flags[1] == 256 &&
              doc.data.layers[0].planes[2].common.flags[1] == 1 && doc.data.layers[1].planes[1].common.flags[1] == 1,
          "cached token changes only chosen first companion");
    check(doc.data.current_layer == 1 && doc.data.layers[0].current_plane == 0 && !doc.modified() && !doc.can_undo() &&
              doc.data.layers[0].planes[1].specific == suffix &&
              doc.data.layers[0].planes[1].raster->same_pixels(pixels),
          "GrayView preserves selection pixels payload history and dirty state");
    const auto generation = doc.state_generation();
    check(!doc.execute_gray_view(0x101) && doc.state_generation() == generation + 1,
          "repeated cached token still advances presentation generation");
    doc.data.layers[0].current_plane = 1;
    check(doc.execute_gray_view(0x201) && doc.data.layers[0].planes[1].common.flags[1] == 0,
          "cached token execution does not requery current plane");
    for (auto token : {1u, 0x100u, 0x103u, 0x301u, 0xffffffffu})
        reject([&] { doc.execute_gray_view(token); });
    check(!doc.execute_gray_view(0), "disabled token is no-op");
    auto opaque = source();
    opaque.layers[0].opaque = true;
    Document transport(opaque);
    check(query_gray_view(transport.data).state == 2 && !transport.execute_gray_view(0x101),
          "opaque first matching owner has no typed presentation command");
    Document modal(source());
    modal.begin_text_preview(77);
    reject([&] { modal.execute_gray_view(0x201); });
    modal.end_text_preview(77);
    check(!modal.modified() && modal.data.layers[0].planes[1].common.flags[1] == 1,
          "modal rejection preserves flags and dirty state");
    auto missing = source();
    missing.layers[0].planes.erase(missing.layers[0].planes.begin() + 1);
    missing.layers[0].current_plane = 0;
    check(query_gray_view(missing).state == 2, "current Color with missing Line disables query");
    missing.layers[0].current_plane = -1;
    check(query_gray_view(missing).token == 0x202, "null current equals missingLine before other comparisons");
    missing = source();
    missing.layers[0].planes.erase(missing.layers[0].planes.begin());
    missing.layers[0].current_plane = 0;
    check(query_gray_view(missing).state == 2, "current Line with missingColor disables");
    missing.layers[0].current_plane = -1;
    check(query_gray_view(missing).token == 0x201, "null current equals missingColor and targetsLine");
    missing.layers[0].planes.clear();
    missing.layers.push_back(source().layers[0]);
    check(query_gray_view(missing).state == 2, "empty first matching root never falls through to later one");
    Document absent(make_document(2, 2));
    check(query_gray_view(absent.data).state == 2 && !absent.execute_gray_view(0x101),
          "absent native root is safe no-op");
}
void rendering_and_history() {
    auto d = source();
    const auto enabled = d.composite();
    d.layers[0].planes[1].common.flags[1] = 256;
    check(d.composite().same_pixels(enabled),
          "0x100 and1 use the same visible rendering rather than grayscale conversion");
    d.layers[0].planes[1].common.flags[1] = 0;
    check(!d.composite().same_pixels(enabled), "zero presentation suppresses the companion");
    Document doc(decode_cel(encode_cel(source())));
    check(doc.can_save_exact() && !doc.modified(), "loaded source is exact-clean");
    doc.set_region_selection(rectangle_selection({1, 0, 2, 2}));
    const auto selected = doc.region_selection;
    check(doc.execute_gray_view(0x201) && !doc.modified() && !doc.can_save_exact() && !doc.can_undo(),
          "non-dirty presentation still invalidates exact raw replay");
    check(doc.region_selection.bounds == selected.bounds && doc.region_selection.state == selected.state,
          "region selection is unchanged");
    doc.execute_gray_view(0x101);
    auto loaded = decode_cel(encode_cel(doc.data));
    check(loaded.layers[0].planes[1].common.flags[1] == 256, "explicit CEL save retains native256 flag");
    doc.data.dga = true;
    loaded = decode_cel(encode_cel(doc.data));
    check(loaded.dga && loaded.layers[0].planes[1].common.flags[1] == 256, "explicit DGA save retainsnative flag");
    auto edited = doc.data;
    edited.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
    BatchContentTarget target;
    target.layer = 0;
    target.raster_planes = {0};
    doc.publish_batch_content(std::move(edited), std::span(&target, 1), true, "independent raster history");
    doc.undo();
    check(doc.can_redo(), "prepare redo branch");
    const auto was_modified = doc.modified();
    doc.execute_gray_view(0x201);
    check(doc.can_redo() && doc.modified() == was_modified, "GrayView neither clears redo nor adds dirty state");
    doc.redo();
    check(doc.data.layers[0].planes[1].common.flags[1] == 0 && doc.can_undo(),
          "unrelated content replay retains later presentation");
}
void cli(const std::string& exe) {
    test_cli::TemporaryDirectory temp;
    const std::filesystem::path dir = temp.path(), input = dir / "in.cel", output = dir / "out.cel";
    write_file_atomic(input, encode_cel(source()));
    const auto before = read_file(input);
    for (const std::string operation : {std::string("gray-view"), std::string("CEL_GRAYVIEW")}) {
        const auto process =
            test_cli::invoke(exe, {std::string(input.string()), std::string(output.string()), operation});
        check(process.code == 0, "actual GrayView CLI completes");
        const auto result = nlohmann::json::parse(process.out);
        check(result["token"].get<int>() == 0x201 && result["changed"].get<bool>() && !result["modified"].get<bool>() &&
                  !result["history_recorded"].get<bool>(),
              "actualCLI reports non-dirty no-history native transition");
        check(decode_cel(read_file(output)).layers[0].planes[1].common.flags[1] == 0 && read_file(input) == before,
              "actualCLI persists presentation and preserves source");
    }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        state();
        rendering_and_history();
        if (argc > 1)
            cli(test_cli::executable(argv[1]));
        std::cout << checks << " GrayView core/CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "GrayView after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
