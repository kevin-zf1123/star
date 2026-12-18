#pragma once
#include "retas/studio/project.hpp"
#include <future>
namespace retas::studio::print {
enum class Paper { A4, A3, B4, Letter };
struct Settings {
    Paper paper{Paper::A4};
    bool landscape{}, fit{true}, frames{true};
    unsigned margin_mm{10}, rows{48}, tracks{8};
    bool operator==(const Settings&) const = default;
};
struct Page {
    int width{}, height{};
    double x{}, y{}, w{}, h{}; // placement in PostScript points relative to the top left
    Bytes deflated;
    Bytes rgb() const;
};
struct Book {
    double width{}, height{};
    std::vector<Page> pages;
    Bytes pdf() const;
};
Book drawing(const DocumentData&, const Settings&);
struct CueLegend {
    std::string dialogue, camera, audio;
    std::array<std::string, 5> kinds;
    std::vector<MediaClip> media;
};
Book sheet(const ScoreData&,
           ScoreBank,
           NativePreferenceEncoding,
           const Settings&,
           const std::string& title,
           const CueLegend& legend = {});
bool present(const Book&);
struct Editor {
    Settings draft;
    bool visible{}, sheet{};
    std::string margin, rows, columns;
    bool preview{};
    std::string error;
    std::future<Book> prepare;
    std::filesystem::path file;
};
} // namespace retas::studio::print
