#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "eps_export_fixture.hpp"
#include <iostream>
namespace {
using namespace retas;
namespace f = eps_fixture;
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
    const auto r = run(exe, {qpath(input), qpath(output), "eps-export"});
    if (r.code)
        throw std::runtime_error(r.error);
    const auto json = nlohmann::json::parse(r.out);
    check(json.is_object(), "EPS CLI emits one JSON result");
    check(json.at("generated").get<bool>() && !r.error.size(), "EPS CLI reports a generated file");
    check(read_file(output) == expected && read_file(input) == before,
          "actual EPS file equals the independent complete byte oracle and keeps native source");
}
void rejected(const std::string& exe, const Path& input, const Path& output, const test_cli::Arguments& options = {}) {
    const auto sentinel = f::bytes("protected\0EPS");
    write_file_atomic(output, sentinel);
    const auto before = read_file(input);
    const auto r = run(exe, test_cli::Arguments{qpath(input), qpath(output), "eps-export"} + options);
    check(r.code != 0 && !r.error.empty(), "invalid EPS request returns an error");
    check(read_file(input) == before && read_file(output) == sentinel,
          "rejected EPS request preserves source and existing destination");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "EPS CLI test receives production executable");
        const auto exe = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temp;
        const auto path = [&](std::string name) { return native(temp.path() + "/" + name); };
        const auto input = path(std::string("原始 CEL.cel")), output = path(std::string("输出.EPS"));
        for (bool dga : {false, true})
            for (int depth : {32, 64})
                for (unsigned alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
                    for (int variant = 0; variant < 15; ++variant) {
                        auto source = f::line_source(variant, depth, alias);
                        source.dga = dga;
                        write_file_atomic(input, encode_cel(source));
                        exported(exe, input, output, f::line_expected(variant));
                    }
        for (unsigned alias : {0x22100001u, 0x22100002u})
            for (int variant = 0; variant < 6; ++variant) {
                write_file_atomic(input, encode_cel(f::paint_source(variant, 64, alias)));
                exported(exe, input, output, f::paint_expected(variant));
            }
        for (bool reverse : {false, true}) {
            write_file_atomic(input, encode_cel(f::mixed_source(reverse)));
            exported(exe, input, output, f::mixed_expected(reverse));
        }
        for (int kind = 0; kind < 4; ++kind) {
            auto source = f::line_source();
            if (kind == 0)
                source.layers[0].family = 0x24400000;
            if (kind == 1)
                source.active_plane()->common.flags[1] = 0;
            if (kind == 2) {
                auto a = decode_vector_line_archive(source.layers[0]);
                a.lines[0].value.archived_bounds = {0, 0, 0, 1};
                source.layers[0].specific = encode_vector_line_archive(a);
                source.layers.push_back(f::paint_source().layers[0]);
            }
            if (kind == 3)
                source.layers[0].common.flags[1] = 0;
            write_file_atomic(input, encode_cel(source));
            const auto sentinel = f::bytes("old EPS stays");
            write_file_atomic(output, sentinel);
            const auto before = read_file(input);
            const auto r = run(exe, {qpath(input), qpath(output), "eps-export"});
            check(r.code == 0 && r.out.contains("\"generated\":false") && read_file(output) == sentinel &&
                      read_file(input) == before,
                  "no-file EPS success keeps existing destination and does not fall through to later roots");
            std::filesystem::remove(output);
            const auto absent = run(exe, {qpath(input), qpath(output), "eps-export"});
            check(absent.code == 0 && !std::filesystem::exists(output),
                  "no-file EPS does not create a new destination");
        }
        write_file_atomic(input, encode_cel(f::line_source()));
        for (const auto& options : std::vector<test_cli::Arguments>{
                 {"--layer", "0"}, {"--plane", "0"}, {"--png16"}, {"--selection-all"}, {"--unknown"}})
            rejected(exe, input, output, options);
        rejected(exe, input, path("wrong.cel"));
        rejected(exe, input, path("wrong.eps.tmp"));
        write_file_atomic(input, encode_cel(f::with_unused_nodes(f::paint_source())));
        exported(exe, input, output, f::paint_expected());
        for (bool reverse : {false, true}) {
            write_file_atomic(input, encode_cel(f::null_start_source(reverse)));
            rejected(exe, input, output);
        }
        auto invalid = f::line_source();
        invalid.layers[0].common.resolution = 0;
        write_file_atomic(input, encode_cel(invalid));
        rejected(exe, input, output);
        write_file_atomic(input, f::bytes("not a CEL"));
        rejected(exe, input, output);
        write_file_atomic(input, encode_cel(f::line_source()));
        const auto before = read_file(input);
        const auto alias = path("source-hardlink.eps");
        std::filesystem::create_hard_link(input, alias);
        const auto same = run(exe, {qpath(input), qpath(alias), "eps-export"});
        check(same.code != 0 && read_file(input) == before && read_file(alias) == before,
              "EPS hardlink output cannot replace its native input");
        const auto directory = path("directory.eps");
        std::filesystem::create_directory(directory);
        write_file_atomic(directory / "keep", f::bytes("keep"));
        const auto failed = run(exe, {qpath(input), qpath(directory), "eps-export"});
        check(failed.code != 0 && read_file(input) == before && read_file(directory / "keep") == f::bytes("keep"),
              "EPS atomic publication failure preserves source and destination directory");
        const auto missing = run(exe, {qpath(path("missing.cel")), qpath(output), "eps-export"});
        check(missing.code != 0, "missing EPS source fails");
        const auto help = run(exe, {"--help"});
        check(help.code == 0 && help.out.contains("eps-export"), "actual process help advertises EPS export");
        std::cout << checks << " EPS process CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "EPS CLI after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
