#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "vector_raw_fixture.hpp"
#include "swf_export_fixture.hpp"
#include <iostream>
namespace {
using namespace retas;
namespace f = swf_fixture;
using Path = std::filesystem::path;
int checks{};
void check(bool v, const char* why) {
    ++checks;
    if (!v)
        throw std::runtime_error(why);
}
std::string qpath(const Path& p) {
    return test_cli::utf8(p);
}
Path native(const std::string& s) {
    return test_cli::path(s);
}
struct Run {
    int code;
    std::string out, error;
};
Run run(const std::string& exe, const test_cli::Arguments& args) {
    const auto p = test_cli::invoke(exe, args);
    return {p.code, p.out, p.error};
}
void exported(const std::string& exe, const Path& input, const Path& output, const Bytes& expected) {
    const auto before = read_file(input);
    const auto r = run(exe, {qpath(input), qpath(output), "swf-export"});
    if (r.code)
        throw std::runtime_error(r.error);
    const auto json = nlohmann::json::parse(r.out);
    check(json.is_object(), "SWF CLI emits one JSON result");
    check(json.at("generated").get<bool>() && !r.error.size(), "SWF CLI reports a generated file");
    check(read_file(output) == expected && read_file(input) == before,
          "actual SWF file equals the independent complete byte oracle and keeps native source");
}
void rejected(const std::string& exe, const Path& input, const Path& output, const test_cli::Arguments& options = {}) {
    const auto sentinel = eps_fixture::bytes("protected\0SWF");
    write_file_atomic(output, sentinel);
    const auto before = read_file(input);
    const auto r = run(exe, test_cli::Arguments{qpath(input), qpath(output), "swf-export"} + options);
    check(r.code != 0 && !r.error.empty(), "invalid SWF request returns an error");
    check(read_file(input) == before && read_file(output) == sentinel,
          "rejected SWF request preserves source and existing destination");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "SWF CLI test receives production executable");
        const auto exe = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temp;
        const auto path = [&](std::string name) { return native(temp.path() + "/" + name); };
        const auto input = path(std::string("原始 CEL.cel")), output = path(std::string("输出.SWF"));
        for (bool dga : {false, true})
            for (int depth : {32, 64})
                for (unsigned alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
                    for (int variant = 0; variant < 14; ++variant)
                        if (variant != 7) {
                            auto source = f::line_source(variant, depth, alias);
                            source.dga = dga;
                            write_file_atomic(input, encode_cel(source));
                            exported(exe, input, output, f::line_expected(variant));
                        }
        for (unsigned alias : {0x22100001u, 0x22100002u})
            for (int variant = 0; variant < 8; ++variant) {
                write_file_atomic(input, encode_cel(f::paint_source(variant, 64, alias)));
                exported(exe, input, output, f::paint_expected(variant));
            }
        for (int count : {255, 256}) {
            write_file_atomic(input, encode_cel(f::many_styles_source(count)));
            exported(exe, input, output, f::many_styles_expected(count));
        }
        write_file_atomic(input, encode_cel(f::many_stops_source()));
        exported(exe, input, output, f::many_stops_expected());
        write_file_atomic(input, encode_cel(f::many_stops_source(256)));
        rejected(exe, input, output);
        for (bool reverse : {false, true}) {
            write_file_atomic(input, encode_cel(f::mixed_source(reverse)));
            exported(exe, input, output, f::mixed_expected(reverse));
        }
        for (bool empty_bounds : {false, true}) {
            write_file_atomic(input, encode_cel(f::hole_source(empty_bounds)));
            exported(exe, input, output, f::hole_expected(empty_bounds));
        }
        for (int kind = 0; kind < 3; ++kind) {
            auto source = f::line_source();
            if (kind == 0)
                source.layers[0].family = 0x24400000;
            if (kind == 1)
                source.layers[0].common.flags[1] = 0;
            if (kind == 2)
                source.current_layer = -1;
            write_file_atomic(input, encode_cel(source));
            if (kind == 2) {
                exported(exe, input, output, f::line_expected());
                continue;
            }
            const auto sentinel = eps_fixture::bytes("old SWF stays");
            write_file_atomic(output, sentinel);
            const auto r = run(exe, {qpath(input), qpath(output), "swf-export"});
            check(r.code == 0 && r.out.contains("\"generated\":false") && read_file(output) == sentinel,
                  "SWF no-root success keeps prior file");
            std::filesystem::remove(output);
            check(run(exe, {qpath(input), qpath(output), "swf-export"}).code == 0 && !std::filesystem::exists(output),
                  "SWF no-root does not create output");
        }
        for (int kind = 0; kind < 3; ++kind) {
            auto source = f::line_source();
            if (kind == 0)
                source.active_plane()->common.flags[1] = 0;
            if (kind == 1)
                source = f::line_source(4);
            if (kind == 2) {
                auto a = decode_vector_line_archive(source.layers[0]);
                a.lines[0].value.archived_bounds = {};
                source.layers[0].specific = encode_vector_line_archive(a);
            }
            write_file_atomic(input, encode_cel(source));
            exported(exe, input, output, f::blank_expected());
        }
        write_file_atomic(input, encode_cel(f::line_source()));
        for (const auto& options : std::vector<test_cli::Arguments>{
                 {"--layer", "0"}, {"--plane", "0"}, {"--png16"}, {"--selection-all"}, {"--unknown"}})
            rejected(exe, input, output, options);
        rejected(exe, input, path("wrong.cel"));
        rejected(exe, input, path("wrong.swf.tmp"));
        const auto expanded = retas_test::raw_vector_fixture::wire(f::expansion_source());
        write_file_atomic(input, expanded);
        const auto repeated = run(exe, {qpath(input), qpath(output), "swf-export"});
        check(repeated.code == 0 && repeated.error.empty() &&
                  nlohmann::json::parse(repeated.out).at("generated").get<bool>(),
              "repeated model references export a complete SWF");
        const auto movie = read_file(output);
        check(movie.size() > 8 && movie[0] == 'F' && movie[1] == 'W' && movie[2] == 'S' && movie[3] == 4 &&
                  movie.size() == (unsigned(movie[4]) | (unsigned(movie[5]) << 8) | (unsigned(movie[6]) << 16) |
                                   (unsigned(movie[7]) << 24)) &&
                  movie[movie.size() - 1] == 0 && movie[movie.size() - 2] == 0 && read_file(input) == expanded,
              "expanded SWF has an exact declared length and end tag and preserves the input");
        auto many = eps_fixture::with_unused_nodes(f::paint_source());
        write_file_atomic(input, encode_cel(many));
        exported(exe, input, output, f::paint_expected());
        // The EPS-only fixture has no outside region in its side loop.
        auto incomplete = eps_fixture::paint_source();
        f::stage(incomplete);
        write_file_atomic(input, encode_cel(incomplete));
        rejected(exe, input, output);
        for (bool reverse : {false, true}) {
            write_file_atomic(input, encode_cel(eps_fixture::null_start_source(reverse)));
            rejected(exe, input, output);
        }
        auto invalid = f::line_source();
        invalid.layers[0].common.resolution = 0;
        write_file_atomic(input, encode_cel(invalid));
        rejected(exe, input, output);
        write_file_atomic(input, eps_fixture::bytes("not a CEL"));
        rejected(exe, input, output);
        write_file_atomic(input, encode_cel(f::line_source()));
        const auto before = read_file(input);
        const auto alias = path("source-hardlink.swf");
        std::filesystem::create_hard_link(input, alias);
        const auto same = run(exe, {qpath(input), qpath(alias), "swf-export"});
        check(same.code != 0 && read_file(input) == before && read_file(alias) == before,
              "SWF hardlink output cannot replace its native input");
        const auto directory = path("directory.swf");
        std::filesystem::create_directory(directory);
        write_file_atomic(directory / "keep", eps_fixture::bytes("keep"));
        const auto failed = run(exe, {qpath(input), qpath(directory), "swf-export"});
        check(failed.code != 0 && read_file(input) == before &&
                  read_file(directory / "keep") == eps_fixture::bytes("keep"),
              "SWF atomic publication failure preserves source and destination directory");
        const auto missing = run(exe, {qpath(path("missing.cel")), qpath(output), "swf-export"});
        check(missing.code != 0, "missing SWF source fails");
        const auto help = run(exe, {"--help"});
        check(help.code == 0 && help.out.contains("swf-export"), "actual process help advertises SWF export");
        std::cout << checks << " SWF process CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "SWF CLI after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
