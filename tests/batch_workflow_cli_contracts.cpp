#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/batch_set_archive.hpp"
#include <iostream>
using namespace retas;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
nlohmann::json run(const std::string& executable, test_cli::Arguments arguments) {
    const auto process = test_cli::invoke(executable, arguments);
    const auto errors = process.error;
    if (process.code != 0)
        throw std::runtime_error(errors);
    check(errors.empty(), "workflow CLI has no diagnostic");
    const auto json = nlohmann::json::parse(process.out);
    check(json.is_object(), "workflow CLI emits one JSON object");
    return json;
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc != 2)
            throw std::runtime_error("CLI executable argument required");
        test_cli::TemporaryDirectory directory;
        const auto base = directory.path();
        const auto path = [](const std::string& p) { return test_cli::path(p); };
        const auto a = base + "/A.cel", b = base + "/B.cel", recipe = base + "/recipe";
        auto data = make_document(5, 3, 32);
        data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(23, 91, 177));
        for (const auto& p : {a, b})
            write_file_atomic(path(p), encode_cel(data));
        auto visibility = default_batch_operation(35);
        visibility.common.layers[0].check = 1;
        const auto prefs = base + "/visibility.pff";
        write_file_atomic(path(prefs), encode_preference_archive(store_batch_operation_preferences(35, visibility)));
        auto result = run(argv[1], {"-", recipe, "batch-set-prefs", "--batch-input", a, "--batch-item", "28", "-",
                                    "--batch-item", "35", prefs});
        check(result["items"].get<int>() == 4, "CLI constructs ordered generic native middle items");
        const auto output = base + "/current.cel";
        result = run(argv[1], {recipe, output, "batch-current", "--document", a});
        check(result["items"].get<int>() == 2 && result["native_status"].get<int>() == 1219,
              "current CLI executes both middle items");
        check(decode_cel(read_file(path(output))).active_plane()->raster->pixel(4, 0) == Pixel::rgba8(23, 91, 177),
              "page mirror goes through actual CLI and native writer");
        result = run(argv[1], {a, "-", "sequence-preview", "--frame", a, "--frame", b, "--steps", "3"});
        check(result["navigated"].get<int>() == 3 && result["index"].get<int>() == 1,
              "sequence preview public entry wraps immediately");
        const auto png = base + "/motion.png";
        result = run(argv[1], {a, png, "motion-check", "--frame", a, "--frame", b, "--steps", "3", "--tick-ms", "41"});
        check(result["cached_frames"].get<int>() == 2 && !result["warming"].get<bool>() &&
                  read_file(path(png)).size() > 8,
              "MotionCheck public entry owns timer and lazy cache and writes a real image");
        const auto sequence_recipe = base + "/sequence-recipe";
        result = run(argv[1], {"-", sequence_recipe, "batch-set-prefs", "--batch-input", a, "--batch-source", "2",
                               "--batch-item", "28", "-"});
        check(std::get<BatchInputItem>(
                  load_batch_set_directory(path(sequence_recipe)).set.lists[0].list->items.front().value)
                      .source_kind == 2,
              "CLI creates Source2 without manual recipe mutation");
        result = run(argv[1], {sequence_recipe, "-", "batch-sequence", "--frame", a, "--frame", b, "--first", "1",
                               "--last", "2", "--dirty", "cancel"});
        check(result["completed"].get<bool>() && result["files"].get<int>() == 2 &&
                  result["restore_attempted"].get<bool>(),
              "Source2 public CLI executes stored recipe and cleanup");
        const auto global_recipe = base + "/global-recipe", own_path = base + "/own.pff",
                   global_path = base + "/global.pff", accepted_path = base + "/accepted.pff";
        auto contrast = default_batch_operation(3);
        contrast.common.layers[0].check = 1;
        contrast.common.own_setting = 0;
        contrast.common.show_dialog = 1;
        write_file_atomic(path(own_path), encode_preference_archive(store_batch_operation_preferences(3, contrast)));
        write_file_atomic(path(accepted_path), read_file(path(own_path)));
        write_file_atomic(path(global_path),
                          encode_preference_archive(PrefArchive{{ascii("Contrast"), pref_i32_payload(50)}}));
        run(argv[1], {"-", global_recipe, "batch-set-prefs", "--batch-input", a, "--batch-item", "3", own_path});
        const auto accepted_output = base + "/accepted.cel", global_output = base + "/global.cel";
        result = run(argv[1], {global_recipe, accepted_output, "batch-current", "--document", a, "--global", "3",
                               global_path, "--settings", "1", accepted_path});
        check(result["native_status"].get<int>() == 1219,
              "accepted Own0 settings resolve supplied global Filter packet through public CLI");
        contrast.common.show_dialog = 0;
        const auto direct = base + "/direct-recipe";
        write_file_atomic(path(own_path), encode_preference_archive(store_batch_operation_preferences(3, contrast)));
        run(argv[1], {"-", direct, "batch-set-prefs", "--batch-input", a, "--batch-item", "3", own_path});
        run(argv[1], {direct, global_output, "batch-current", "--document", a, "--global", "3", global_path});
        check(decode_cel(read_file(path(accepted_output))).active_plane()->raster->pixel(4, 0) ==
                      decode_cel(read_file(path(global_output))).active_plane()->raster->pixel(4, 0) &&
                  decode_cel(read_file(path(global_output))).active_plane()->raster->pixel(4, 0) !=
                      decode_cel(read_file(path(a))).active_plane()->raster->pixel(4, 0),
              "accepted Own0 packet produces the same pixels as directly resolved global settings");
        const auto native = base + "/native";
        result = run(argv[1], {"-", native, "batch-set-prefs-native", "--batch-input", a, "--batch-item", "29", "-"});
        check(result["items"].get<int>() == 3, "native preference CLI writes generic subtype");
        result = run(argv[1], {native, base + "/native-current.cel", "batch-current", "--document", a, "--native"});
        check(result["items"].get<int>() == 1, "native host recipe reaches current execution");
        std::cout << checks << " Batch workflow CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "After " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
