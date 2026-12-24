#include "app.hpp"
#include "interchange.hpp"
#include "../../canvas/layer_composite.hpp"
#include "../media/bake.hpp"
#include "../media/psd_preview.hpp"
#include "../project/cut_io.hpp"
#include "../project/labels.hpp"
#include "../project/publish_directory.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "retas/studio/exposure.hpp"
#include <algorithm>
#include <iomanip>
#include <sstream>

namespace retas::studio {
namespace {
fs::path new_file(fs::path file, std::string_view extension) {
    if (!file.has_extension())
        file += path_of(std::string(extension));
    if (!ascii_lower(utf8(file.filename())).ends_with(extension))
        throw std::invalid_argument("export.mismatch");
    return file;
}
}  // namespace
Bytes interchange::drawing(still::Source source, bool dga) {
    if (!dga)
        return media::export_psd(source.drawing, source.code, source.profile.working);
    auto data = media::bake_export(std::move(source.drawing), media::DeliveryKind::Drawing, source.code);
    NativePreviewOptions preview{};
    preview.drawing_plane_inks = true;
    return encode_cel(data, SavePolicy::LegacyCanonical, false, 1, preview);
}
void App::export_interchange(std::string_view format) {
    if (dialog || !project.active_id() || project.blank() || exporting.valid())
        return;
    const bool dga = format == "dga";
    auto name = path_of(project.active().name).filename().replace_extension(dga ? ".dga" : ".psd");
    auto id = project.active_id();
    playing = false;
    dialog = true;
    window->save_file(utf8(name), [this, dga, id, serial = project_serial](std::string file) {
        dialog = false;
        rebuild = true;
        if (serial != project_serial || id != project.active_id() || file.empty() || exporting.valid())
            return;
        try {
            auto target = new_file(path_of(file), dga ? ".dga" : ".psd");
            exporting =
                std::async(std::launch::async, [source = still::Source::capture(project), target, dga]() mutable {
                    storage_detail::write_new_checked(target, interchange::drawing(std::move(source), dga), {});
                });
            message(tr("export.bake"), false);
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    });
}

namespace interchange {
namespace {
std::string quote_csv(std::string text) {
    std::string value = "\"";
    // Spreadsheet readers evaluate untrusted fields that start with a formula.
    auto first = text.find_first_not_of(" \r\n\t");
    if (first != text.npos && std::string_view("=+-@").find(text[first]) != text.npos)
        value += "'";
    for (char ch : text) {
        if (ch == '"')
            value += '"';
        value += ch;
    }
    return value + '"';
}
std::string token(std::string_view value) {
    // TNZ uses TIStream quoted tokens rather than XML character entities.
    std::string out = "\"";
    for (unsigned char c : value) {
        if (c == '\\' || c == '"')
            out += '\\';
        out += c < 32 ? ' ' : char(c);
    }
    return out + '"';
}
std::string padded(std::size_t index) {
    auto s = std::to_string(index);
    return std::string(4 - std::min<std::size_t>(s.size(), 4), '0') + s;
}
still::Result expose(const still::Result& source, const StageSample& sample, int w, int h) {
    if (w <= 0 || h <= 0 || std::uint64_t(w) * h > 128 * 1024 * 1024)
        throw std::invalid_argument("export.dimensions");
    std::vector<PreviewPixel> src(source.rgba.size() / 4), out(std::size_t(w) * h);
    for (std::size_t i = 0; i < src.size(); ++i) {
        const auto* p = source.rgba.data() + i * 4;
        auto flatten = [p](int j) { return std::uint8_t(255 - ((255 - p[j]) * p[3] + 127) / 255); };
        src[i] = {flatten(0), flatten(1), flatten(2), p[3]};
    }
    resample_exposure(src, source.width, source.height, out, w, h, sample);
    still::Result result{w, h, source.dpi, Bytes(out.size() * 4), source.profile};
    for (std::size_t i = 0; i < out.size(); ++i)
        if (out[i].a) {
            const auto pixel = canvas::straight_color(out[i]);
            auto* q = result.rgba.data() + 4 * i;
            q[0] = pixel.r >> 8;
            q[1] = pixel.g >> 8;
            q[2] = pixel.b >> 8;
            q[3] = out[i].a;
        }
    return result;
}
}  // namespace
Bytes csv(const ScoreData& sheet, ScoreBank bank, NativePreferenceEncoding encoding) {
    const auto& tracks = layers(sheet, bank);
    std::string result = "\xef\xbb\xbf"
                         "Frame";
    std::vector<std::string> held(tracks.size());
    for (auto& t : tracks)
        result += "," + quote_csv(decode_native_preference_text(t.name, encoding));
    result += "\r\n";
    for (int f = 0; f < sheet.general.frame_count; ++f) {
        result += std::to_string(f + 1);
        for (std::size_t j = 0; j < tracks.size(); ++j) {
            auto mark = exposure(tracks[j].cells.at(f), encoding);
            if (mark.mark == Mark::Drawing)
                held[j] = std::move(mark.label);
            if (mark.mark == Mark::Blank)
                held[j].clear();
            result += "," + quote_csv(mark.mark == Mark::Inbetween ? "○" : mark.mark == Mark::Reverse ? "●" : held[j]);
        }
        result += "\r\n";
    }
    return {result.begin(), result.end()};
}
Scene Scene::capture(const Project& project, ScoreBank bank) {
    if (!project.sheet() || !project.active_id() || project.frame_count() <= 0)
        throw std::invalid_argument("work.need_sheet");
    Scene out;
    const auto& stage = project.stage();
    const auto& data = project.sheet()->data();
    const auto& rows = layers(data, bank);
    const auto& base = project.active().document->data.base;
    out.frames = project.frame_count();
    out.fps = project.frame_rate();
    out.dpi = base.dpi > 0 ? base.dpi : 144;
    auto [w, h] = stage.size(base.width(), base.height());
    out.width = w;
    out.height = h;
    std::set<std::string> used;
    std::vector<std::size_t> order;
    std::set<std::size_t> placed;
    auto visit = [&](auto&& self, StageId parent) -> void {
        for (auto id : stage.children(parent)) {
            const auto& n = *stage.find(id);
            if (n.group())
                self(self, id);
            else if (n.kind == StageKind::Artwork && n.bank == bank && n.row < rows.size() &&
                     placed.insert(n.row).second)
                order.push_back(n.row);
        }
    };
    visit(visit, 0);
    for (std::size_t j = 0; j < rows.size(); ++j)
        if (!placed.contains(j))
            order.push_back(j);
    for (auto j : order) {
        const auto& row = rows[j];
        auto* node = stage.track(bank, j);
        Level level;
        auto title = decode_native_preference_text(row.name, project.encoding());
        if (title.empty())
            title = "Level";
        level.name = title;
        for (int n = 2; !used.insert(level.name).second; ++n)
            level.name = title + " " + std::to_string(n);
        std::map<Frame, std::size_t> index;
        std::optional<DrawingId> id;
        for (std::size_t f = 0; f < row.cells.size() && f < std::size_t(out.frames); ++f) {
            if (row.cells[f].marker & 9) {
                id = project.resolve(bank, j, f);
                if (!id && held_label(data, bank, j, f, project.encoding()))
                    throw std::invalid_argument("finish.unrestored");
            }
            if (!id)
                continue;
            auto sample = stage.sample(node, double(f), base.width(), base.height());
            for (auto* n = node; n; n = stage.find(n->parent)) {
                if (!n->look.eye(f).value_or(true))
                    sample.opacity = 0;
                sample.opacity *= std::min(100u, n->look.opacity) * .01;
            }
            if (sample.opacity <= 0)
                continue;
            if (!out.sources.contains(*id)) {
                auto& source = project.drawing(*id);
                if (!source.document)
                    throw std::invalid_argument("finish.unrestored");
                out.sources.emplace(*id, still::Source{source.document->data,
                                                       {},
                                                       project.animation_paper(),
                                                       project.metadata().color(),
                                                       project.encoding()});
            }
            auto [entry, inserted] = index.try_emplace(Frame{*id, sample}, index.size() + 1);
            if (inserted)
                level.pictures.push_back(entry->first);
            auto number = entry->second;
            if (!level.cells.empty() && level.cells.back().number == number &&
                level.cells.back().row + level.cells.back().count == f)
                ++level.cells.back().count;
            else
                level.cells.push_back({f, 1, number});
        }
        if (!level.cells.empty())
            out.levels.push_back(std::move(level));
    }
    if (out.levels.empty())
        throw std::invalid_argument("export.empty");
    return out;
}
void Scene::write(const fs::path& directory) const {
    auto target = fs::absolute(directory);
    cut_io::DirectoryStage stage(target.parent_path());
    auto images = stage.root() / "drawings";
    fs::create_directory(images);
    // The standalone compositor looks up scenes.xml before reading the
    // scene. Keep the project self-contained, even on a fresh installation
    // with no OpenToonz sandbox project or user preferences.
    constexpr std::string_view folders = R"xml(<project>
<version>70 1</version>
<folders>
<folder name="scenes" path="."/>
<folder name="drawings" path="drawings"/>
<folder name="inputs" path="inputs"/>
<folder name="extras" path="extras"/>
<folder name="outputs" path="outputs"/>
<folder name="palettes" path="palettes"/>
</folders>
</project>
)xml";
    constexpr std::string_view descriptor = R"xml(<parentProject type="projectFolder">"."</parentProject>
)xml";
    for (auto folder : {"inputs", "extras", "outputs", "palettes"})
        fs::create_directory(stage.root() / folder);
    auto write_project_text = [&](const fs::path& relative, std::string_view contents) {
        storage_detail::write_new_checked(stage.root() / relative, ascii(contents), {});
    };
    write_project_text("scenes.xml", descriptor);
    write_project_text(path_of(utf8(target.filename()) + "_otprj.xml"), folders);
    std::ostringstream scene;
    scene.imbue(std::locale::classic());
    scene << std::setprecision(14) << "<tnz version=\"71.1\" framecount=\"" << frames
          << "\">\n"
             "<generator>\"STAR\"</generator><properties><outputs>\n";
    for (auto name : {"main", "preview"})
        scene << "<output name=\"" << name << "\"><range>0 " << frames - 1 << "</range><step>1</step><fps>" << fps
              << "</fps></output>\n";
    scene << "</outputs></properties>\n<levelSet><levels>\n";
    const auto count = levels.size();
    for (std::size_t i = 0; i < count; ++i) {
        auto& level = levels[i];
        auto stem = "L" + padded(i + 1);
        scene << "<level id=\"" << i + 1 << "\">" << token(level.name) << " <info dpix=\"" << dpi << "\" dpiy=\"" << dpi
              << "\"/><path>\"$scenefolder/drawings/" << stem << "..png\"</path></level>\n";
        still::Result cached;
        DrawingId last{};
        still::Options opts;
        opts.compression = 1;
        for (std::size_t j = 0; j < level.pictures.size(); ++j) {
            const auto& [id, transform] = level.pictures[j];
            if (id != last || cached.rgba.empty()) {
                cached = still::process(sources.at(id), opts);
                last = id;
            }
            auto image = transform.neutral() && cached.width == width && cached.height == height
                             ? still::encode(cached, opts)
                             : still::encode(expose(cached, transform, width, height), opts);
            storage_detail::write_new_checked(images / (stem + "." + padded(j + 1) + ".png"), image, {});
        }
    }
    scene << "</levels></levelSet>\n<xsheet><columns>\n";
    for (std::size_t i = 0; i < count; ++i) {
        scene << "<levelColumn id=\"" << count + i + 1 << "\"><status>0</status><cells>\n";
        for (auto& c : levels[i].cells)
            scene << "<cell>" << c.row << " " << c.count << " <level id=\"" << i + 1 << "\"/> " << padded(c.number)
                  << " 0</cell>\n";
        scene << "</cells><fx><Toonz_columnFx id=\"" << 2 * count + i + 1
              << "\"><params></params><ports></ports><numberId>" << i + 1 << "</numberId><fxId>Column" << i + 1
              << "</fxId></Toonz_columnFx></fx></levelColumn>\n";
    }
    scene
        << "</columns><pegbars>\n<pegbar id=\"Camera1\" activeboth=\"yes\"><parent id=\"Table\" handle=\"B\" parentHandle=\"B\"></parent>"
           "<camera><cameraSize>"
        << width / dpi << " " << height / dpi << "</cameraSize><cameraRes>" << width << " " << height
        << "</cameraRes><cameraXPrevalence>1</cameraXPrevalence></camera></pegbar>\n";
    for (std::size_t i = 0; i < count; ++i)
        scene << "<pegbar id=\"Col" << i + 1
              << "\"><parent id=\"Table\" handle=\"B\" parentHandle=\"B\"></parent><name>" << token(levels[i].name)
              << "</name></pegbar>\n";
    scene << "</pegbars><fxnodes><internal></internal><terminal>";
    for (std::size_t i = 0; i < count; ++i)
        scene << "<fxnode><Toonz_columnFx id=\"" << 2 * count + i + 1 << "\"/></fxnode>\n";
    scene << "</terminal><xsheet><Toonz_xsheetFx id=\"" << 3 * count + 1
          << "\"><params></params><ports></ports><numberId>1</numberId>"
             "<fxId>Xsheet1</fxId></Toonz_xsheetFx></xsheet><output><Toonz_outputFx id=\""
          << 3 * count + 2 << "\"><params></params><ports><source><Toonz_xsheetFx id=\"" << 3 * count + 1
          << "\"/></source></ports>"
             "<numberId>1</numberId><fxId>Output1</fxId></Toonz_outputFx></output></fxnodes></xsheet></tnz>\n";
    auto contents = scene.str();
    storage_detail::write_new_checked(stage.root() / (path_of(utf8(target.filename()) + ".tnz")),
                                      {reinterpret_cast<const std::uint8_t*>(contents.data()), contents.size()}, {});
    stage.commit(target);
}
}  // namespace interchange
void App::export_timeline(std::string_view format) {
    if (!project.sheet() || dialog || exporting.valid())
        return;
    auto stem = project.cut_name();
    if (stem.empty())
        stem = "STAR";
    auto format_name = std::string(format);
    auto extension = format == "ATS" ? std::string(".ats.json") : "." + ascii_lower(format_name);
    auto destination = [this, serial = project_serial, page = project.current_timeline(), lane = bank, format_name,
                        extension, stem](std::string file) {
        dialog = false;
        rebuild = true;
        if (file.empty() || serial != project_serial || !project.sheet() || project.current_timeline() != page ||
            exporting.valid())
            return;
        try {
            if (format_name == "toonz") {
                auto target = path_of(file) / cut_io::component(stem);
                exporting = std::async(std::launch::async, [copy = interchange::Scene::capture(project, lane), target] {
                    copy.write(target);
                });
            } else {
                auto target = new_file(path_of(file), extension);
                if (format_name == "ATS") {
                    auto future = project.save_production_async({}, target);
                    exporting =
                        std::async(std::launch::async, [job = std::move(future)]() mutable { (void)job.get(); });
                } else {
                    auto snapshot = project.sheet()->snapshot_for_save();
                    auto code = project.encoding();
                    exporting =
                        std::async(std::launch::async, [doc = std::move(snapshot), code, target, lane, format_name] {
                            Bytes bytes;
                            if (format_name == "CSV")
                                bytes = interchange::csv(doc.data(), lane, code);
                            else if (format_name == "XDTS")
                                bytes = export_xdts(doc, lane, code, doc.exchange_source(lane), utf8(target.stem()));
                            else if (format_name == "SXF")
                                bytes = encode_score(doc.data());
                            else
                                throw std::invalid_argument("export.mismatch");
                            storage_detail::write_new_checked(target, bytes, {});
                        });
                }
            }
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    };
    dialog = true;
    if (format == "toonz")
        window->open_folder(std::move(destination));
    else
        window->save_file(stem + extension, std::move(destination));
}
}  // namespace retas::studio
