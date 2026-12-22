#include "../../src/studio/media/clip.hpp"
#include "../../src/studio/media/stage_catalog.hpp"
#include "retas/brush/engine.hpp"
#include "retas/studio/exposure.hpp"
#include "support.hpp"
#include "retas/image_codecs.hpp"
#include <algorithm>
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
void inspect(const fs::path& file) {
    if (ascii_lower(utf8(file.extension())) != ".clip") {
        auto index = media::layer_catalog(file);
        require(!index.items.empty(), "empty PSD catalog");
        std::cout << "PSD layers " << index.items.size() << std::endl;
        for (auto& row : index.items) {
            if (row.folder)
                continue;
            auto layer = media::reference_layer(file, row.id);
            std::cout << "  " << row.name << " " << layer->width << "x" << layer->height << " visible=" << row.visible
                      << std::endl;
            require(layer->width && layer->height, "empty layer extent");
        }
        return;
    }
    const auto catalog = media::clip_catalog(file);
    std::cout << "Catalog " << catalog.title << " layers=" << catalog.items.size() << ", " << catalog.tracks
              << " tracks " << catalog.frames << " frames at " << catalog.fps << " fps\n"
              << std::flush;
    auto animation = media::read_clip_animation(file, {65001});
    if (!animation) {
        require(!catalog.tracks, "recognised animation did not import");
        auto source = media::read_clip_image(file);
        if (source.native)
            std::cout << "Native " << source.native->width << " x " << source.native->height << "\n";
        else
            std::cout << "Saved PNG " << source.preview.size() << "\n";
        return;
    }
    for (auto& track : animation->tracks) {
        std::string last;
        std::cout << track.name << " [" << track.visible << "] " << track.films.size() << " cels";
        for (std::size_t n = 0; n < track.sequence.size(); ++n)
            if (!n || track.sequence[n] != last) {
                last = track.sequence[n];
                std::cout << " " << (n + 1) << "=" << last;
            }
        std::cout << "\n";
    }
    if (!animation->tracks.empty() && !animation->tracks.back().films.empty()) {
        auto name = animation->tracks.back().films.front().name;
        auto layer = std::ranges::find(catalog.items, name, &media::LayerItem::name);
        require(layer != catalog.items.end(), "CLIP exposure absent in layer browser");
        auto pixels = media::reference_layer(file, layer->id);
        auto& d = animation->tracks.back().films.front().drawing;
        require(pixels->width == d.base.width() && pixels->height == d.base.height(), "CLIP layer preview dimensions");
    }
    auto p = Project::from_animation(std::move(*animation));
    const auto& g = p.sheet()->data().general;
    auto page = p.active().document->data.base;
    std::size_t lines{}, raw_points{}, parts{};
    for (auto& d : p.drawings()) {
        for (auto& layer : d.document->data.layers)
            for (auto& plane : layer.planes)
                if (plane.ink)
                    for (auto& stroke : plane.ink->strokes) {
                        ++lines;
                        raw_points += stroke->samples.size();
                        parts += stroke->path ? stroke->path->geometry.spans.size() : 0;
                    }
    }
    std::cout << page.width() << "x" << page.height() << "@" << page.dpi << " frame=" << (g.current_frame + 1)
              << " track=" << g.current_layer << " drawings=" << p.drawings().size()
              << " missing=" << p.exposure_report().missing.size() << " strokes=" << lines << " samples=" << raw_points
              << " spans=" << parts << " ICC=" << p.metadata().color().working.size() << '\n'
              << std::flush;
    require(p.root().empty() && p.source_path().empty() && p.import_origin() == file && p.modified(),
            "source file selected as native save target");
    require(g.frame_count == catalog.frames && g.fps == catalog.fps && g.layer_count == catalog.tracks,
            "imported timeline range");
    Temporary root;
    auto output = root.path / "import.star";
    p.finish_cut(p.publish_cut(output, ScoreBank::Derived, true).get());
    auto opened = Project::open(output);
    require(opened.sheet()->data().derived_layers == p.sheet()->data().derived_layers &&
                opened.drawings().size() == p.drawings().size(),
            "imported timing or film count lost");
    std::size_t reloaded = 0;
    for (auto& d : opened.drawings())
        for (auto& layer : d.document->data.layers)
            for (auto& plane : layer.planes)
                if (plane.ink)
                    reloaded += plane.ink->strokes.size();
    require(reloaded == lines, "serialized DGA lost editable material");
    for (auto& d : opened.drawings())
        require(!d.ink_mismatch, "material no longer matches native stroke");
    std::cout << "Saved and reopened " << fs::file_size(output) << " bytes\n";
}
void linked_timing() {
    using namespace media;
    Temporary root;
    auto dir = root.path / "art";
    fs::create_directories(dir);
    std::array<std::string, 3> options{"x,s,z", "xx,ss,zz", "dir"};
    require(StageCatalog::classify("A2_ZZR.psd", options) == FilmStage::Chief &&
                StageCatalog::classify("_001_lo.clip", options) == FilmStage::Layout &&
                StageCatalog::classify("B2_s_r.jpg", options) == FilmStage::Supervisor &&
                StageCatalog::classify("D1_dir.png", options) == FilmStage::Direction &&
                StageCatalog::classify("D1_r.png", options) == FilmStage::Key,
            "stage suffix");
    auto disk = root.path / "profile";
    auto cut = root.path / "scene";
    StageLink link{dir, {}, FilmStage::Chief};
    StageCatalog::save_links(disk, cut, std::span(&link, 1));
    auto links = StageCatalog::read_links(disk, cut);
    require(links.size() == 1 && links[0].file == dir && links[0].role == FilmStage::Chief &&
                StageCatalog::read_links(disk, root.path / "different").empty(),
            "per-project reference paths");
    StageCatalog::save_links(disk, cut, {});
    require(StageCatalog::read_links(disk, cut).empty() && fs::exists(dir), "unlist touched source");
    StageCatalog album;
    auto& file = album.files.emplace_back();
    file.layers.fps = 24;
    file.layers.frames = 8;
    file.layers.timeline = {{41, "A", true, {{0, 0, ""}, {2, 18, "4a"}, {4, 47, "4b"}, {6, 0, ""}}},
                            {42, "A", false, {{0, 49, "7"}}}};
    require(!album.exposure(0, 0, 0) && album.exposure(0, 0, 2)->layer == 18 && album.exposure(0, 0, 3)->layer == 18 &&
                album.exposure(0, 0, 2, 12)->layer == 47 && !album.exposure(0, 0, 6) && !album.exposure(0, 0, 8) &&
                album.exposure(0, 1, 2)->layer == 49,
            "linking lost a hold, blank, same-name track or rate");
}
void inspect_directory(const fs::path& folder) {
    using namespace media;
    auto book = StageCatalog::scan({{folder}}, {"x,s,z", "xx,ss,zz", "en"});
    require(!book.files.empty(), "reference directory is empty");
    std::cout << "catalog " << book.files.size() << " files, " << book.unavailable.size() << " missing\n";
    for (std::size_t i = 0; i < book.files.size(); ++i) {
        auto& file = book.files[i];
        auto& layers = file.layers;
        if (layers.timeline.empty())
            continue;
        std::cout << file.title << " " << int(file.role) << " " << layers.timeline.size() << " tracks\n";
        auto full = read_clip_animation(file.access.file, {65001});
        require(full && full->tracks.size() == layers.timeline.size(), "missing timeline track");
        for (std::size_t j = 0; j < layers.timeline.size(); ++j) {
            auto& source = full->tracks[j];
            auto& track = layers.timeline[j];
            require(track.visible == source.visible && track.name == source.name, "layer order or visibility");
            unsigned used = 0;
            for (std::size_t f = 0; f < source.sequence.size(); ++f) {
                auto key = book.exposure(i, j, f);
                auto label = source.sequence.at(f);
                require(bool(key) == !label.empty(), "wrong held frame");
                if (key) {
                    auto* sample = track.at(unsigned(f));
                    require(sample && sample->label == label && sample->image == key->layer,
                            "frame number disagreement");
                    auto node = std::ranges::find(layers.items, key->layer, &LayerItem::id);
                    require(node != layers.items.end() && node->name == label, "wrong layer selected");
                    ++used;
                }
            }
            if (used && track.visible) {
                auto first = std::ranges::find_if(track.holds, [](const auto& row) { return bool(row.image); });
                auto image = StageCatalog::load(file.access, first->image);
                require(image && image->width && image->height, "blank linked frame");
                auto cel = decode_cel(encode_cel(reference_pixels(*image)));
                require(cel.base.width() == image->width && cel.base.height() == image->height, "snapshot resized");
            }
            std::cout << "  " << track.name << " " << track.visible << " " << used << "/" << source.sequence.size()
                      << '\n';
        }
    }
}
void imported() {
    ImportedAnimation sample;
    sample.name = "C10";
    sample.fps = 24;
    sample.current = 3;
    auto& first = sample.tracks.emplace_back();
    first.name = "A";
    first.sequence = {"", "1", "1", "a0.5", "a0.5", "", "2"};
    for (auto name : {"1", "a0.5", "2"})
        first.films.push_back({name, make_document(80, 50)});
    sample.tracks.push_back({"B", false, {{"1", make_document(80, 50)}}, {"1", "1", "1", "", "", "", ""}});
    auto p = Project::from_animation(std::move(sample));
    auto which = [&](int t, int f) { return p.resolve(ScoreBank::Derived, t, f); };
    require(!which(0, 0) && which(0, 1) == which(0, 2) && which(0, 2) != which(1, 2) && which(0, 3) == p.active_id() &&
                p.active().number == "a0.5" && !which(0, 5) && which(0, 6) && !which(1, 3),
            "film name lookup, exposure hold or explicit gap");
}
}  // namespace
int main(int argc, char** argv) try {
    imported();
    linked_timing();
    for (int i = 1; i < argc; ++i) {
        auto path = fs::absolute(path_of(argv[i]));
        if (fs::is_directory(path))
            inspect_directory(path);
        else
            inspect(path);
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
