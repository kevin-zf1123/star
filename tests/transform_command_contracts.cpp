#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document.hpp"
#include <iostream>
namespace {
using namespace retas;
using Command = FloatingTransformCommand;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, "invalid or cancelled command rejects");
}
const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255), green = Pixel::rgba8(0, 255, 0),
           yellow = Pixel::rgba8(255, 255, 0);
Document make(int depth = 32) {
    auto data = make_document(2, 2, depth);
    data.layers[0].common.flags[2] = data.layers[0].planes[0].common.flags[2] = 1;
    auto& r = *data.active_plane()->raster;
    r.set_pixel(0, 0, red);
    r.set_pixel(1, 0, blue);
    r.set_pixel(0, 1, green);
    r.set_pixel(1, 1, yellow);
    Document d(std::move(data));
    d.set_region_selection(rectangle_selection({0, 0, 2, 2}, {}, {2, 2}));
    return d;
}
void pixels(const Raster& r, std::array<Pixel, 4> expected) {
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
            check(r.pixel(x, y) == expected[std::size_t(y * 2 + x)], "literal released/accepted pixel map");
}
void query_and_dispatch() {
    const std::array names{"EDIT_TRANSFORM_SCALING",       "EDIT_TRANSFORM_ROTATE",     "EDIT_TRANSFORM_REVERSE_H",
                           "EDIT_TRANSFORM_REVERSE_V",     "transform-scale",           "transform-rotate",
                           "transform-reverse-horizontal", "transform-reverse-vertical"};
    const std::array commands{Command::Scale, Command::Rotate, Command::ReverseHorizontal, Command::ReverseVertical};
    for (std::size_t i = 0; i < names.size(); ++i)
        check(floating_transform_command(names[i]) == commands[i % 4], "public names map to native command IDs");
    check(std::uint32_t(commands[0]) == 40084 && std::uint32_t(commands[1]) == 40085 &&
              std::uint32_t(commands[2]) == 40087 && std::uint32_t(commands[3]) == 40082 &&
              !floating_transform_command("MIRROR_H"),
          "public quartet stays distinct from page geometry");
    auto d = make();
    const auto gen = d.state_generation();
    check(!d.execute_floating_transform_command(Command(0)).handled && d.state_generation() == gen,
          "unknown enum is NotHandled without mutation");
    check(query_floating_transform_command(d) == 1, "selection and ordinary current plane enable query");
    d.data.active_plane()->raster.reset();
    check(query_floating_transform_command(d) == 1, "query does not probe payload");
    d.data.active_plane()->common.opacity_mode = 4;
    check(query_floating_transform_command(d) == 2, "AlphaCopy disables query");
    d.data.active_plane()->common.opacity_mode = 3;
    check(query_floating_transform_command(d) == 1, "other blend modes remain query enabled");
    d.data.current_layer = -1;
    check(query_floating_transform_command(d) == 2, "missing current target safely disables query");
    d.data.current_layer = 0;
    d.data.layers[0].opaque = true;
    check(query_floating_transform_command(d) == 2, "opaque target safely disables query");
    d = make();
    d.set_region_selection(cleared_selection());
    check(query_floating_transform_command(d) == 2, "no selection disables query");
    auto outcome = d.execute_floating_transform_command(Command::ReverseHorizontal);
    check(outcome.handled && outcome.begin == FloatingTransformBegin::NoSelection && !outcome.state_changed &&
              !outcome.session_active && !outcome.outcome.history,
          "forced execution without selection is Handled but not successful");
    d.vector_indication_active = true;
    check(query_floating_transform_command(d) == 1, "global indication enables local query");
    for (auto command : commands) {
        auto unsupported = make();
        unsupported.data.active_plane()->common.opacity_mode = 3;
        const auto before = encode_cel(unsupported.data);
        const auto result = unsupported.execute_floating_transform_command(command);
        check(result.handled && result.begin == FloatingTransformBegin::Unsupported && !result.state_changed &&
                  !result.session_active && encode_cel(unsupported.data) == before,
              "enabled query does not imply capture profile support");
    }
    auto latent = make(64);
    latent.data.active_plane()->raster = Raster(2, 2, 64);
    latent.data.active_plane()->raster->set_pixel(0, 0, {1, 2, 3, 255});
    const auto result = latent.execute_floating_transform_command(Command::ReverseHorizontal);
    check(result.handled && result.begin == FloatingTransformBegin::NoUsablePayload && result.state_changed &&
              !result.outcome.history && !latent.has_floating_transform() && latent.modified() && !latent.can_undo(),
          "completed capture with no helper is Handled and retains dirty tail without history");
    check(latent.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(255, 255, 255, 0),
          "NoUsablePayload preserves completed source cut");
}
void sessions() {
    for (auto command : {Command::Scale, Command::Rotate}) {
        auto d = make();
        const auto original = encode_cel(d.data);
        const auto result = d.execute_floating_transform_command(command, 123);
        const auto initial = d.floating_transform()->state();
        check(result.handled && result.begin == FloatingTransformBegin::Started && result.session_active &&
                  result.state_changed && !result.outcome.history && initial.origin == 123 && !d.can_undo(),
              "Scale/Rotate starts an exclusive staged session without public history");
        check(initial.operation ==
                  (command == Command::Scale ? FloatingTransformOperation::Scale : FloatingTransformOperation::Rotate),
              "fresh command chooses its native operation");
        const auto preview = floating_transform_scale_packet(initial.packet, -2, 3, {0, 0});
        d.preview_floating_transform(preview);
        const auto generation = d.state_generation();
        const auto again = d.execute_floating_transform_command(command);
        check(again.handled && !again.begin && !again.state_changed && again.session_active &&
                  d.state_generation() == generation && d.floating_transform()->state().packet == preview &&
                  d.floating_transform()->state().records == initial.records,
              "same mode returns without rebasing or committing pending preview");
        const auto other = command == Command::Scale ? Command::Rotate : Command::Scale;
        d.execute_floating_transform_command(other);
        const auto switched = d.floating_transform()->state();
        check(switched.packet == initial.packet && switched.records == initial.records &&
                  switched.operation != initial.operation,
              "different mode rebuilds released bounds and ignores pending crossing/pivot without a record");
        d.cancel_floating_transform();
        check(!d.has_floating_transform() && !d.can_undo() && encode_cel(d.data) == original,
              "cancel restores capture without a new history item");
    }
    for (int depth : {32, 64})
        for (auto command : {Command::ReverseHorizontal, Command::ReverseVertical}) {
            auto d = make(depth);
            const auto original = encode_cel(d.data);
            const auto result = d.execute_floating_transform_command(command);
            check(result.handled && result.begin == FloatingTransformBegin::Started && result.outcome.accepted &&
                      result.outcome.history && result.outcome.changed && !result.session_active &&
                      result.records == 2 && d.can_undo(),
                  "fresh reverse accepts immediately as one compound history");
            const auto expected = command == Command::ReverseHorizontal ? std::array{blue, red, yellow, green}
                                                                        : std::array{green, yellow, red, blue};
            pixels(*d.data.active_plane()->raster, expected);
            d.undo();
            check(encode_cel(d.data) == original && !d.can_undo() && d.can_redo(),
                  "single undo restores original capture");
            d.redo();
            pixels(*d.data.active_plane()->raster, expected);
        }
    for (bool rotate : {false, true}) {
        auto d = make();
        d.set_region_selection(rectangle_selection({0, 0, 2, 1}, {}, {2, 2}));
        d.execute_floating_transform_command(rotate ? Command::Rotate : Command::Scale);
        const auto initial = d.floating_transform()->state();
        d.preview_floating_transform(rotate ? floating_transform_rotate_packet(initial.packet, 90, {7, 9})
                                            : floating_transform_scale_packet(initial.packet, -2, 2, {0, 0}));
        auto result = d.execute_floating_transform_command(Command::ReverseHorizontal);
        auto state = d.floating_transform()->state();
        const auto r = d.floating_transform()->transformed_plane(0, 0);
        check(result.session_active && !result.outcome.accepted && state.operation == initial.operation &&
                  state.records == initial.records + 1 && state.bounds.width == 2 && state.bounds.height == 1 &&
                  state.packet.pivot == initial.packet.pivot && state.packet.angle == 0 && state.packet.reversals == 0,
              "active reverse drops numeric preview, keeps released pivot and previous mode");
        check(r.width == 2 && r.height == 1 && r.pixel(0, 0) == blue && r.pixel(1, 0) == red,
              "active reverse uses released two-pixel payload");
        d.execute_floating_transform_command(Command::ReverseHorizontal);
        check(d.floating_transform()->state().records == initial.records + 2,
              "repeated reversal appends separate records");
        d.accept_floating_transform();
        pixels(*d.data.active_plane()->raster, {red, blue, green, yellow});
    }
    auto bounded = make();
    bounded.set_region_selection(rectangle_selection({0, 0, 2, 1}, {}, {2, 2}));
    bounded.execute_floating_transform_command(Command::ReverseHorizontal);
    pixels(*bounded.data.active_plane()->raster, {blue, red, green, yellow});
    {
        auto d = make();
        d.set_region_selection(rectangle_selection({0, 0, 2, 1}, {}, {2, 2}));
        d.execute_floating_transform_command(Command::Scale);
        d.release_floating_transform_scale(
            floating_transform_scale_packet(d.floating_transform()->state().packet, 2, 2, {1, 1}));
        const auto released = d.floating_transform()->state();
        check(released.bounds.width == 4 && released.bounds.height == 2 && released.delta != std::array<int, 2>{} &&
                  released.records == 2,
              "negative-edge released scale has expanded live helper and nonzero delta");
        d.preview_floating_transform(floating_transform_scale_packet(released.packet, 3, 1, {0, 0}));
        d.execute_floating_transform_command(Command::Rotate);
        const auto rebased = d.floating_transform()->state();
        check(rebased.packet == released.packet && rebased.records == 2 &&
                  rebased.operation == FloatingTransformOperation::Rotate,
              "mode switch restores last released four-by-two corners and pivot after twelve-by-two preview");
        d.execute_floating_transform_command(Command::ReverseHorizontal);
        const auto state = d.floating_transform()->state();
        const auto raster = d.floating_transform()->transformed_plane(0, 0);
        check(state.records == 3 && state.operation == FloatingTransformOperation::Rotate && raster.width == 4 &&
                  raster.height == 2,
              "reverse retains released extent and active Rotate mode after helper expansion");
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 4; ++x)
                check(raster.pixel(x, y) == (x < 2 ? blue : red),
                      "expanded released payload reverses to literal blue blue red red rows");
        d.cancel_floating_transform();
        pixels(*d.data.active_plane()->raster, {red, blue, green, yellow});
    }
    for (bool active : {false, true}) {
        auto d = make();
        if (active)
            d.execute_floating_transform_command(Command::Rotate);
        const auto wire = encode_cel(d.data);
        const auto generation = d.state_generation();
        std::stop_source stop;
        stop.request_stop();
        rejects([&] { d.execute_floating_transform_command(Command::ReverseHorizontal, 0, stop.get_token()); });
        check(encode_cel(d.data) == wire && d.state_generation() == generation && d.has_floating_transform() == active,
              "pre-cancelled command preserves session and capture state");
        if (active) {
            d.execute_floating_transform_command(Command::ReverseHorizontal);
            d.cancel_floating_transform();
            pixels(*d.data.active_plane()->raster, {red, blue, green, yellow});
        }
    }
}
struct Run {
    int code;
    std::string out, error;
};
Run run(const std::string& exe, const test_cli::Arguments& args) {
    const auto p = test_cli::invoke(exe, args);
    return {p.code, p.out, p.error};
}
void cli(const std::string& exe) {
    test_cli::TemporaryDirectory dir;
    const auto in = dir.file(std::string("元 ; $(literal).cel")), out = dir.file("result.dga");
    const auto path = [](const std::string& s) { return test_cli::path(s); };
    auto d = make();
    d.data.dga = true;
    auto sibling = d.data.layers[0];
    sibling.planes[0].raster->set_pixel(0, 0, yellow);
    d.data.layers.push_back(sibling);
    const auto bytes = encode_cel(d.data);
    write_file_atomic(path(in), bytes);
    for (const std::string name : {"EDIT_TRANSFORM_REVERSE_H", "transform-reverse-horizontal",
                                   "EDIT_TRANSFORM_REVERSE_V", "transform-reverse-vertical", "EDIT_TRANSFORM_SCALING",
                                   "transform-scale", "EDIT_TRANSFORM_ROTATE", "transform-rotate"}) {
        const bool horizontal = name.ends_with("_H") || name.ends_with("horizontal"),
                   vertical = name.ends_with("_V") || name.ends_with("vertical");
        test_cli::Arguments args{in, out, name, "--selection-all"};
        if (!horizontal && !vertical)
            args << "--transform-reverse" << "horizontal";
        const auto r = run(exe, args);
        if (r.code)
            throw std::runtime_error(r.error);
        const auto report = nlohmann::json::parse(r.out);
        check(report["handled"].get<bool>() && report["query_state"].get<int>() == 1 &&
                  report["begin"].get<std::string>() == "started" && report["history"].get<bool>() &&
                  report["records"].get<int>() == 2,
              "native and friendly aliases report handled capture and compound acceptance");
        const auto reopened = decode_cel(read_file(path(out)));
        check(reopened.dga && reopened.layers.size() == 2 && reopened.layers[1].common.flags[2] == 1 &&
                  reopened.layers[1].planes[0].common.flags[2] == 1,
              "default routing preserves marked sibling capture and DGA envelope");
        pixels(*reopened.layers[0].planes[0].raster,
               vertical ? std::array{green, yellow, red, blue} : std::array{blue, red, yellow, green});
        check(reopened.layers[1].planes[0].raster->pixel(vertical ? 0 : 1, vertical ? 1 : 0) == yellow &&
                  read_file(path(in)) == bytes,
              "marked sibling is transformed and source bytes survive");
    }
    const auto no = run(exe, {in, out, "EDIT_TRANSFORM_REVERSE_H"});
    const auto report = nlohmann::json::parse(no.out);
    check(no.code == 0 && report["handled"].get<bool>() && report["begin"].get<std::string>() == "no-selection" &&
              report["query_state"].get<int>() == 2 && !report["history"].get<bool>(),
          "CLI reports normal Handled NoSelection independently from query");
    for (bool rotate : {false, true}) {
        const test_cli::Arguments steps = rotate ? test_cli::Arguments{"--transform-rotate", "90", "1", "1"}
                                                 : test_cli::Arguments{"--transform-scale", "2",   "2",   "0", "0",
                                                                       "--transform-scale", "0.5", "0.5", "0", "0"};
        const auto r =
            run(exe, test_cli::Arguments{in, out, rotate ? "EDIT_TRANSFORM_ROTATE" : "EDIT_TRANSFORM_SCALING",
                                         "--selection-all"} +
                         steps);
        if (r.code)
            throw std::runtime_error(r.error);
        const auto object = nlohmann::json::parse(r.out);
        check(object["history"].get<bool>() && object["records"].get<int>() == (rotate ? 2 : 3),
              "CLI executes explicit numeric rotate and consecutive scale releases");
        pixels(*decode_cel(read_file(path(out))).layers[0].planes[0].raster,
               rotate ? std::array{Pixel{}, green, Pixel{}, yellow} : std::array{red, blue, green, yellow});
    }
    for (const test_cli::Arguments bad : std::vector<test_cli::Arguments>{
             {"EDIT_TRANSFORM_SCALING", "--selection-all"},
             {"EDIT_TRANSFORM_REVERSE_H", "--selection-all", "--transform-reverse", "horizontal"},
             {"EDIT_TRANSFORM_ROTATE", "--selection-all", "--transform-scale", "0", "1", "0", "0"},
             {"EDIT_TRANSFORM_SCALING", "--selection-all", "--transform-scale", "1e12", "1", "0", "0"}}) {
        const Bytes sentinel{1, 3, 7};
        write_file_atomic(path(out), sentinel);
        const auto r = run(exe, test_cli::Arguments{in, out} + bad);
        check(r.code != 0 && !r.error.empty() && read_file(path(out)) == sentinel && read_file(path(in)) == bytes,
              "invalid or late failing public command preserves existing output and source bytes");
    }
    auto unsupported = make();
    unsupported.data.active_plane()->common.opacity_mode = 3;
    write_file_atomic(path(in), encode_cel(unsupported.data));
    const Bytes sentinel{1, 2, 3};
    write_file_atomic(path(out), sentinel);
    const auto failed = run(exe, {in, out, "EDIT_TRANSFORM_REVERSE_H", "--selection-all"});
    check(failed.code != 0 && read_file(path(out)) == sentinel,
          "enabled-query unsupported profile fails without saving");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "receive production CLI");
        query_and_dispatch();
        sessions();
        cli(test_cli::executable(argv[1]));
        std::cout << checks << " transform command checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Transform command failed after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
