#include "print.hpp"
#include "support.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
namespace {
using namespace retas;
using namespace retas::studio;
void check_pdf(const print::Book& pages, const fs::path& output) {
    auto encoded = pages.pdf();
    std::string_view bytes(reinterpret_cast<const char*>(encoded.data()), encoded.size());
    require(bytes.starts_with("%PDF-1.4") && bytes.ends_with("%%EOF\n"), "PDF boundaries");
    auto offset = bytes.rfind("startxref\n");
    require(offset != bytes.npos, "missing cross-reference table");
    auto xref = std::stoull(std::string(bytes.substr(offset + 10)));
    require(bytes.substr(xref).starts_with("xref\n0 "), "bad cross-reference table position");
    auto row = bytes.find("0000000000 65535 f \n", xref);
    for (std::size_t i = 1; i <= pages.pages.size() * 3 + 2; ++i) {
        auto at = std::stoull(std::string(bytes.substr(row + 20 * i, 10)));
        require(bytes.substr(at).starts_with(std::to_string(i) + " 0 obj"),
                "invalid page, image or stream reference");
    }
    if (!output.empty() && !fs::exists(output))
        write_file_atomic(output, encoded);
}
void run(fs::path destination) {
    auto art = Project::create(100, 75, 100, 1, false);
    auto& data = art.active().document->data;
    data.active_plane()->raster->set_pixel(16, 31, Pixel::rgba8(250, 100, 20));
    print::Settings prefs;
    prefs.fit = false;
    auto page = print::drawing(data, prefs);
    require(page.pages.size() == 1 && page.pages[0].w == 72. && page.pages[0].h == 54., "preserve physical size");
    auto rgb = page.pages[0].rgb();
    auto i = std::size_t(31 * 100 + 16) * 3;
    require(rgb[i] == 250 && rgb[i + 1] == 100 && rgb[i + 2] == 20 && rgb.front() == 255,
            "print selected colors on white");
    check_pdf(page, destination.empty() ? fs::path{} : destination / "drawing.pdf");
    CutSpec spec;
    spec.frames = 51;
    spec.tracks = 4;
    spec.hold = 2;
    spec.drawings = 3;
    spec.width = 20;
    spec.height = 28;
    auto cut = Project::create_cut(spec);
    prefs.landscape = true;
    prefs.tracks = 3;
    prefs.rows = 32;
    auto pages = print::sheet(cut.sheet()->data(), ScoreBank::Derived, cut.encoding(), prefs, "STAR 001");
    require(pages.pages.size() == 4 && pages.width > pages.height, "pagination by tracks and frame range");
    require(pages.pages[0].rgb() != pages.pages[2].rgb(), "repeated first page");
    check_pdf(pages, destination.empty() ? fs::path{} : destination / "timeline.pdf");
    auto& s = *cut.sheet();
    std::array<Bytes, 1> dialogue{ascii("voice")};
    s.write_voice(1, dialogue);
    ScoreMotionObject motion;
    motion.common.kind_flags = 2;
    motion.common.field6 = 16;
    motion.common.frame0 = 27;
    motion.common.frame1 = 33;
    motion.attributes = ScoreTextAttributes{0xffffff, 0, 1, 12, ascii("PAN"), {}};
    s.edit_motion({}, motion);
    auto annotated =
        print::sheet(s.data(), ScoreBank::Derived, cut.encoding(), prefs, "STAR 001", {"Dialogue", "Camera"});
    require(annotated.pages.size() == 4 && annotated.pages.front().rgb() != pages.pages.front().rgb(),
            "sheet notes absent from PDF");
    s.write_voice(1, std::array<Bytes, 1>{ascii("test")});
    auto changed =
        print::sheet(s.data(), ScoreBank::Derived, cut.encoding(), prefs, "STAR 001", {"Dialogue", "Camera"});
    require(annotated.pages.front().rgb() != changed.pages.front().rgb() &&
                annotated.pages.back().rgb() == changed.pages.back().rgb(),
            "voice change did not remain on its own sheet page");
    check_pdf(annotated, destination.empty() ? fs::path{} : destination / "notes.pdf");
    prefs.rows = 0;
    refused([&] { print::sheet(cut.sheet()->data(), ScoreBank::Derived, cut.encoding(), prefs, ""); }, "zero rows");
}
} // namespace
int main(int argc, char** argv) {
    try {
        run(argc > 1 ? fs::absolute(argv[1]) : fs::path{});
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
