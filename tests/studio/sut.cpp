#include "../../src/tools/process_area.hpp"
#include "../../src/tools/gradient.hpp"
#include "../../src/io/brush/sut.hpp"
#include "../../src/io/brush/sut_catalog.hpp"
#include "retas/brush/archive.hpp"
#include "retas/studio/project.hpp"
#include "support.hpp"
#include "../../src/studio/paths.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <zlib.h>
#include <cstdio>
#include <numeric>
#include <iostream>
#if defined(_WIN32) && defined(_MSC_VER)
#include <winsqlite/winsqlite3.h>
#else
#include <sqlite3.h>
#endif
using namespace retas;
using namespace retas::brush;
using namespace retas::studio;

namespace {
void choose_catalog(const fs::path& root) {
    auto install = root / "Studio", data = root / "CELSYS";
    auto factory = install / "App/Settings/PAINT/Tool/chinese_sc/EditImageTool.todb";
    auto user = data / "CLIPStudioPaintVer1_5_0/Tool/EditImageTool.todb";
    auto materials = data / "CLIPStudioCommon/Material";
    for (auto folder : {factory.parent_path(), user.parent_path(), materials})
        fs::create_directories(folder);
    {
        sqlite3* raw{};
        require(sqlite3_open(utf8(factory).c_str(), &raw) == SQLITE_OK, "create factory catalog");
        std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
        require(
            sqlite3_exec(raw,
                         "CREATE TABLE Manager(RootUuid BLOB); INSERT INTO Manager VALUES(x'01');"
                         "CREATE TABLE Node(NodeUuid BLOB, NodeName TEXT, NodeFirstChildUuid BLOB, NodeNextUuid BLOB, "
                         "NodeVariantID INTEGER, NodeInputOp INTEGER, NodeOutputOp INTEGER, NodeRangeOp INTEGER);"
                         "INSERT INTO Node VALUES(x'01','Drawing',x'02',x'00',0,0,0,0);"
                         "INSERT INTO Node VALUES(x'02','Ink / Soft',x'03',x'04',0,0,0,0);"
                         "INSERT INTO Node VALUES(x'03','Fine',x'00',x'00',1,11,11,0);"
                         "INSERT INTO Node VALUES(x'04','Lines',x'05',x'00',0,0,0,0);"
                         "INSERT INTO Node VALUES(x'05','Bold',x'00',x'00',2,11,11,0);",
                         nullptr, nullptr, nullptr) == SQLITE_OK,
            "write local catalog tree");
    }
    fs::copy_file(factory, user);
    const auto original = read_file(factory);
    auto chosen = sut::installed_catalog(install, materials, "zh-Hans");
    require(chosen && chosen->database == factory && !chosen->roots.empty() && chosen->roots.front() == materials,
            "manual installation or first material search root was ignored");
    auto entries = sut::list(*chosen);
    require(entries.size() == 2 && entries[0].id == "csp-03" && entries[0].box == "Ink / Soft" &&
                entries[0].group == "Drawing / Ink / Soft" && entries[1].title == "Bold" && entries[1].box == "Lines",
            "parent names, slash in group or native sibling order lost");
    for (auto folder : {data, user.parent_path(), user.parent_path().parent_path(), fs::path{}}) {
        auto source = sut::installed_catalog(folder, materials);
        require(source && source->database == user && source->roots.front() == materials, "copied Tool folder lookup");
    }
    fs::create_directory(root / "empty");
    require(!sut::installed_catalog(root / "empty", materials), "invalid explicit source fell back to installed tools");
    require(read_file(factory) == original && read_file(user) == original, "browsing wrote a CSP database");
}
void make_sut(const fs::path& file, bool damaged = false) {
    sqlite3* raw{};
    const auto rc = sqlite3_open(utf8(file).c_str(), &raw);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    require(rc == SQLITE_OK, "temporary brush db");
    require(sqlite3_exec(
                raw,
                "CREATE TABLE Node(NodeUuid BLOB, NodeName TEXT, NodeVariantID INTEGER);"
                "CREATE TABLE Variant(VariantID INTEGER, BrushSize REAL, CompositeMode INTEGER, "
                "BrushSizeEffector BLOB, BrushInOutTarget BLOB, UseDualBrush INTEGER, DualSize REAL, "
                "DualFlow INTEGER,BrushUseIn INTEGER, BrushInLength REAL, BrushEnableSnap INTEGER, "
                "BrushUseVectorMagnet INTEGER,BrushVectorMagnetPower INTEGER, BrushEraseAllLayer INTEGER, "
                "BrushUseVectorEraser INTEGER,BrushVectorEraserType INTEGER, BrushVectorEraserReferAllLayer INTEGER,"
                "BrushUseReferLayer INTEGER, FillReferVectorCenter INTEGER, FillUseExpand INTEGER,"
                "FillExpandLength REAL, FillExpandLengthUnit INTEGER, FillExpandType INTEGER, FillColorMargin REAL);"
                "INSERT INTO Node VALUES(x'3141', '  Ink  ', 2);"
                "INSERT INTO Variant(VariantID,BrushSize,CompositeMode) VALUES(1,37,0);",
                nullptr, nullptr, nullptr) == SQLITE_OK,
            "write sample tables");
    Writer response;
    for (auto n : std::array{48, 16 | 64, 16, 7, 0, 0, 0, 0, damaged ? 45 : 44, 0, 100, 0, 12, 2, 16})
        response.i32(n);
    for (auto x : {0., 0., 1., 1.})
        response.f64(x);
    Writer targets;
    for (auto n : std::array{12, 2, 12, 1001, 1, 13, 51001, 1, 27})
        targets.i32(n);
    sqlite3_stmt* stmt{};
    require(sqlite3_prepare_v2(
                raw, "INSERT INTO Variant VALUES(2,8.5,2,?,?,1,12.5,85,1,3.25,0,1,45,1,1,2,0,1,1,1,-2.5,2,1,7.25)", -1,
                &stmt, nullptr) == SQLITE_OK,
            "active variant statement");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> own(stmt, sqlite3_finalize);
    require(
        sqlite3_bind_blob(stmt, 1, response.data.data(), int(response.data.size()), SQLITE_TRANSIENT) == SQLITE_OK &&
            sqlite3_bind_blob(stmt, 2, targets.data.data(), int(targets.data.size()), SQLITE_TRANSIENT) == SQLITE_OK &&
            sqlite3_step(stmt) == SQLITE_DONE,
        "active variant write");
}
void embedded_material(const fs::path& directory, unsigned channels, bool preview = false) {
    // Minimal native container with two present tiles on either side of
    // an absent tile. The right-hand tile has one visible column.
    auto label = [](Writer& w, std::string_view tag, bool little = false) {
        for (std::uint8_t c : tag) {
            w.u8(little ? c : 0);
            w.u8(little ? 0 : c);
        }
    };
    Writer row;
    label(row, "Parameter");
    for (auto value : {513, preview ? 4 : 1, 3, 1})
        row.u32(value);
    for (unsigned tile = 0; tile < 3; ++tile) {
        label(row, "BlockDataBeginChunk");
        row.u32(tile);
        const auto block_size = 65536u * (channels == 3 ? 5 : channels + 1);
        row.u32(block_size);
        row.u32(256);
        row.u32(256);
        row.u32(tile != 1);
        if (tile != 1) {
            Bytes raw(65536, tile ? 217 : 86);
            if (channels == 1)
                raw.resize(block_size, tile ? 127 : 255);
            if (channels == 3) {
                raw.resize(block_size);
                for (std::size_t i = 65536; i < raw.size(); i += 4) {
                    raw[i] = tile ? 77 : 110;
                    raw[i + 1] = 119;
                    raw[i + 2] = 148;
                    raw[i + 3] = 31;
                }
            }
            uLongf size = compressBound(raw.size());
            Bytes compressed(size);
            require(compress2(compressed.data(), &size, raw.data(), raw.size(), 6) == Z_OK,
                    "material tile compression");
            row.u32(static_cast<std::uint32_t>(4 + size));
            Writer length(Endian::Little);
            length.u32(static_cast<std::uint32_t>(size));
            row.raw(length.data);
            row.raw(std::span(compressed).first(size));
        }
        row.u32(17);
        label(row, "BlockDataEndChunk");
    }
    auto n = row.data.size();
    const unsigned leaf = channels ? 4096 : 1024;
    require(n >= 128 && n <= leaf - 35, "test leaf size");
    Writer page;
    page.u8(13);
    page.u16(0);
    page.u16(1);
    page.u16(leaf - 3 - n);
    page.u8(0);
    page.u16(leaf - 3 - n);
    page.data.resize(leaf - 3 - n);
    page.u8(128 | (n >> 7));
    page.u8(n & 127);
    page.u8(1);
    page.raw(row.data);
    Writer c2f(Endian::Little);
    for (auto value : {137, 67, 50, 70, 13, 10, 26, 10})
        c2f.u8(value);
    auto part = [&](std::string_view kind, const Bytes& contents) {
        c2f.u32(contents.size());
        auto key = ascii(kind);
        c2f.raw(key);
        c2f.raw(contents);
        auto crc = crc32(0, key.data(), 4);
        if (!contents.empty())
            crc = crc32(crc, contents.data(), contents.size());
        c2f.u32(crc);
    };
    part("HEAD", {});
    part("dATA", Bytes(5130));
    Writer second;
    second.u16(0);
    if (channels)
        second.data.resize(2 + 3072);
    second.raw(page.data);
    if (preview) {
        // 12 KiB is divisible by both 1 KiB and 4 KiB. The shorter preview
        // is on a 4 KiB boundary, but the larger tip is on the first leaf.
        second.data.resize(2 + 3072);
        page.data[leaf - n + 2 * std::string_view("Parameter").size() + 7] = 1;
        second.raw(page.data);
        second.data.resize(2 + 7 * 1024);
    }
    part("dATA", second.data);
    part("TAIL", {});
    Bytes tar(512);
    auto field = [&](std::size_t at, std::string_view value) {
        std::copy(value.begin(), value.end(), tar.begin() + at);
    };
    char buffer[16];
    field(0, "data/material.layer");
    field(156, "0");
    field(257, "ustar");
    std::snprintf(buffer, sizeof(buffer), "%011o", unsigned(c2f.data.size()));
    field(124, buffer);
    field(148, "        ");
    auto sum = std::accumulate(tar.begin(), tar.end(), 0u);
    std::snprintf(buffer, sizeof(buffer), "%06o", sum);
    field(148, buffer);
    tar[154] = 0;
    tar.insert(tar.end(), c2f.data.begin(), c2f.data.end());
    tar.resize((tar.size() + 511) / 512 * 512 + 1024);
    auto file = directory / (std::string(preview ? "contact" : "paper") + std::to_string(channels) + ".sut");
    make_sut(file);
    auto store = [&] {
        sqlite3* raw{};
        const auto rc = sqlite3_open(utf8(file).c_str(), &raw);
        std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
        require(rc == SQLITE_OK, "material db");
        require(sqlite3_exec(raw,
                             "CREATE TABLE IF NOT EXISTS MaterialFile(OriginalPath TEXT, FileData BLOB);"
                             "DELETE FROM MaterialFile;",
                             nullptr, nullptr, nullptr) == SQLITE_OK,
                "material row");
        sqlite3_exec(raw, "ALTER TABLE Variant ADD COLUMN BrushPatternImageArray BLOB;", nullptr, nullptr, nullptr);
        sqlite3_exec(raw, "ALTER TABLE Variant ADD COLUMN TextureImage BLOB;", nullptr, nullptr, nullptr);
        auto exec = [&](const char* sql, const Bytes& data) {
            sqlite3_stmt* st{};
            require(sqlite3_prepare_v2(raw, sql, -1, &st, nullptr) == SQLITE_OK, "material insert statement");
            std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> finish(st, sqlite3_finalize);
            require(sqlite3_bind_blob(st, 1, data.data(), int(data.size()), SQLITE_TRANSIENT) == SQLITE_OK &&
                        sqlite3_step(st) == SQLITE_DONE,
                    "material insert");
        };
        Writer names;
        label(names, ".:local:paper:data:material.layer", true);
        exec("UPDATE Variant SET BrushPatternImageArray=? WHERE VariantID=2", names.data);
        exec("UPDATE Variant SET TextureImage=? WHERE VariantID=2", names.data);
        exec("INSERT INTO MaterialFile VALUES('.:local:paper:data:material.layer',?)", tar);
    };
    store();
    auto lib = sut::read(file, true);
    auto& mask = *lib.front().style->tips.at(0);
    require(mask.width == 513 && mask.height == (preview ? 4 : 1) && mask.pixels.size() == 513u * mask.height &&
                mask.pixels[255] == 86 && !mask.pixels[256] && !mask.pixels[511] && mask.pixels[512] == 217,
            "embedded material has a seam or incorrect transparent tile");
    const auto& paper = *lib.front().style->paper;
    require(mask.color_channels() == channels && paper.tones.empty() && paper.pixels.size() == mask.pixels.size(),
            "paper must use its own coverage mask");
    if (channels == 1)
        require(mask.tones.front() == 255 && mask.tones[256] == 255 && mask.tones.back() == 127 && !paper.pixels[0] &&
                    paper.pixels.back() == 217 * 128 / 255,
                "gray or transparent samples lost in extraction");
    if (channels == 3)
        require(mask.tones[0] == 148 && mask.tones[1] == 119 && mask.tones[2] == 110 && mask.tones[256 * 3] == 255 &&
                    mask.tones.back() == 77 &&
                    paper.pixels.front() == (86 * (255 - ((29 * 110 + 150 * 119 + 77 * 148 + 128) >> 8)) + 127) / 255,
                "straight BGRx or independent paper luma decoding");
    auto parked = std::make_shared<Style>(*lib.front().style);
    parked->pattern_enabled(false);
    parked->quality = 2;
    lib.front().style = parked;
    auto path = directory / "inactive.sut";
    write_file_atomic(path, sut::encode(sut::drawing_tool(lib.front()), 144));
    auto inactive = sut::read(path, false).front();
    require(inactive.style->tips.empty() && inactive.style->parked_tips.size() == 1 && inactive.style->quality == 2,
            "inactive material was lost or stamped on import");
    auto restored = *inactive.style;
    restored.pattern_enabled(true);
    require(restored.tips.size() == 1 && restored.tips.front()->pixels == mask.pixels,
            "cannot reactivate a stored tip");
    tar[512 + c2f.data.size() - 1] ^= 1;
    store();
    refused([&] { sut::read(file, true); }, "corrupted material checksum was accepted");
}
void exercise(const fs::path& directory) {
    auto file = directory / "Ink.sut";
    make_sut(file);
    auto bytes = read_file(file);
    auto lib = sut::read(file, true);
    require(lib.size() == 1 && lib.front().title == "Ink" && lib.front().id == "csp-3141", "active variant name");
    const auto& brush = *lib.front().style;
    require(brush.size == 8.5 && brush.blend == Composite::Normal &&
                brush.source_blend == unsigned(Composite::Multiply),
            "default multiply conversion");
    require(!brush.snap && brush.vector_magnet && brush.magnet_power == .45 && brush.erase_all && brush.vector_erase &&
                brush.erase_mode == 2 && !brush.erase_intersections_all && brush.limit_reference &&
                brush.reference_center && brush.expand_reference && brush.reference_growth == -2.5 &&
                brush.reference_unit == 2 && brush.reference_method == 1 && brush.reference_tolerance == .0725,
            "reference and vector options were lost or used the wrong units");
    auto save = directory / "eraser-profile.msgpack";
    save_library(save, lib);
    auto copy = read_library(save).front().style;
    require(copy->reference_tolerance == brush.reference_tolerance &&
                copy->reference_growth == brush.reference_growth && copy->erase_mode == 2 && !copy->snap &&
                copy->vector_magnet,
            "editing lost normalized brush options");
    const auto& size = brush.control(Channel::Size);
    require(size.flags == 16 && size.minimum == .07 && size.pressure.points.size() == 2 &&
                size.pressure.value(.5) == .5,
            "integrated pressure curve");
    require(brush.dual && brush.dual_enabled && brush.dual->size == 12.5 && brush.dual->flow == .85 &&
                brush.taper.at(1001) == .13 && brush.dual->taper.at(1001) == .27 && brush.dual->start_length == 3.25,
            "dual tip or target ownership");
    require(sut::read(file, false).front().style->blend == Composite::Multiply && read_file(file) == bytes,
            "source blend or private source changed");
    auto bad = directory / "invalid.sut";
    make_sut(bad, true);
    refused([&] { sut::read(bad, true); }, "truncated brush curve accepted");
    write_file_atomic(bad, ascii("not a brush"));
    refused([&] { sut::read(bad, true); }, "unrecognized container accepted");
}
void gradient_file(const fs::path& folder) {
    auto path = folder / "gradient.sut";
    sqlite3* raw{};
    require(sqlite3_open(utf8(path).c_str(), &raw) == SQLITE_OK, "temporary gradient db");
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    require(
        sqlite3_exec(
            raw,
            "CREATE TABLE Node(NodeUuid BLOB, NodeName TEXT, NodeVariantID INTEGER, NodeInputOp, NodeOutputOp, NodeRangeOp);"
            "CREATE TABLE Variant(VariantID, GradationData BLOB, GradationShapeKind, GradationRepeatType,"
            " GradationMakeLayer, ShapeStartCenter, GradationDither, CompositeMode);"
            "INSERT INTO Node VALUES(x'0776','Ramp',8,52,52,0);"
            "INSERT INTO Variant VALUES(8,NULL,2,3,0,1,0,27);",
            nullptr, nullptr, nullptr) == SQLITE_OK,
        "gradient fixture");
    Writer w;
    for (auto n : {24, 28, 3, 16, 1, 4})
        w.u32(n);
    for (auto v : {0u, 0u,     0u, 0xffffffffu, 17u, 0u, 2u, 0xff00ff00u, 0x34563456u, 0u, 0x80808080u,
                   0u, 12288u, 0u, 0u,          0u,  0u, 0u, 2u,          32768u,      0u})
        w.u32(v);
    for (auto x : {0., 0., 1., 0.})
        w.f64(x);
    auto put = [&] {
        sqlite3_stmt* stmt{};
        require(sqlite3_prepare_v2(raw, "UPDATE Variant SET GradationData=?", -1, &stmt, nullptr) == SQLITE_OK,
                "gradient blob");
        std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> holder(stmt, sqlite3_finalize);
        require(sqlite3_bind_blob(stmt, 1, w.data.data(), int(w.data.size()), SQLITE_TRANSIENT) == SQLITE_OK &&
                    sqlite3_step(stmt) == SQLITE_DONE,
                "save gradient fixture");
    };
    put();
    auto original = read_file(path);
    auto book = sut::read_collection(path, true, 144);
    const auto& o = book.tools.at(0).settings;
    auto& g = o.ramp;
    require(o.erase && !g.dither && g.center && g.mix == RampMix::Perceptual && g.luminance == 4 &&
                g.shape == RampShape::Ellipse && g.edge == RampEdge::Clip && g.stops.size() == 3 &&
                g.stops[0].rate.size() == 2 && g.stops[0].ink == RampInk::Primary &&
                g.stops[2].ink == RampInk::Secondary && g.stops[1].at == .375 && g.stops[1].rgb[1] == 0x3456 &&
                g.stops[1].opacity == 0x8080 && read_file(path) == original,
            "gradient format or live binding");
    w.data.pop_back();
    put();
    refused([&] { sut::read_collection(path, true, 144); }, "truncated gradient curve accepted");
    w.data.resize(24);
    w.data[8] = 0x7f;
    put();
    refused([&] { sut::read_collection(path, true, 144); }, "oversized gradient table accepted");
}
void run_gradient(const sut::RegisteredTool& item) {
    const auto& cfg = item.settings;
    if (item.recipe->tool != Tool::Gradient && !contours(cfg.output))
        return;
    StrokeOptions options;
    options.process = cfg;
    options.tool = item.recipe->tool;
    options.color = 0xffff00000000ffffull;
    options.secondary_color = 0xffffffff00000000ull;
    auto project = Project::create(352, 161, 144, 1, false);
    auto& doc = *project.active().document;
    auto& target = *doc.data.active_plane()->raster;
    using Path = std::vector<ToolPoint>;
    if (contours(cfg.output)) {
        for (int y = 0; y < 161; ++y) {
            target.set_pixel(30, y, Pixel::rgba8(237, 105, 0));
            target.set_pixel(301, y, Pixel::rgba8(11, 31, 255));
        }
        options.input_path = std::make_shared<const Path>(Path{{153, 83}});
    } else {
        if (cfg.erase)
            for (int y = 0; y < 161; ++y)
                for (int x = 0; x < 352; ++x)
                    target.set_pixel(x, y, Pixel::rgba8(8, 89, 23));
        options.input_path = std::make_shared<const Path>(Path{{39, 42}, {278, 100}});
    }
    const auto before = target;
    const auto layers = doc.data.layers.size();
    require(apply_region(doc, options) && !doc.data.active_plane()->raster->same_pixels(before),
            "imported gradient left no pixels");
    auto after = *doc.data.active_plane()->raster;
    doc.undo();
    require(doc.data.layers.size() == layers && doc.data.active_plane()->raster->same_pixels(before),
            "imported gradient undo");
    doc.redo();
    require(doc.data.active_plane()->raster->same_pixels(after), "imported gradient redo");
}
void corrections(const fs::path& dir) {
    auto path = dir / "correction.sut";
    sqlite3* raw{};
    require(sqlite3_open(utf8(path).c_str(), &raw) == SQLITE_OK, "create correction library");
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    auto exec = [&](const char* sql) {
        require(sqlite3_exec(raw, sql, nullptr, nullptr, nullptr) == SQLITE_OK, "write vector tool fixture");
    };
    exec(
        "CREATE TABLE Node(NodeUuid BLOB,NodeName,NodeVariantID,NodeInputOp,NodeOutputOp,NodeRangeOp);"
        "CREATE TABLE Variant(VariantID,BrushSize,BrushSizeSyncViewScale,VectorUseConnect,VectorConnectLevel,"
        "VectorConnectDifferent,VectorUseSmooth,VectorSmoothLevel,VectorSmoothCorner,VectorWholeForSmooth,"
        "VectorPinchArea,VectorPinchOperation,VectorPinchLevel,VectorPressureForPinchLevel,VectorAddVeretexByPinch,"
        "VectorConnectByPinch,LineWidthOperation,LineWidthSubtractValue,LineWidthDivideValue,LineWidthRemainCoreLine,"
        "VectorAddVertexByLineWidth,LineWidthSmoothLengthValue);"
        "INSERT INTO Node VALUES(x'21','Simplify',1,10,81,0),(x'22','Connect',2,10,81,0),"
        "(x'23','Pinch',3,82,82,0),(x'24','Width',4,10,83,0);"
        "INSERT INTO Variant (VariantID,BrushSize,VectorUseConnect,VectorUseSmooth,VectorSmoothLevel,"
        "VectorWholeForSmooth,VectorConnectDifferent,VectorConnectLevel) VALUES(1,92,0,1,4,1,0,6),(2,48,1,1,3,0,1,7);"
        "INSERT INTO Variant (VariantID,VectorPinchArea,VectorPinchOperation,VectorPinchLevel,VectorPressureForPinchLevel,"
        "VectorAddVeretexByPinch,VectorConnectByPinch) VALUES(3,104,1,27,1,1,1);"
        "INSERT INTO Variant (VariantID,BrushSize,BrushSizeSyncViewScale,LineWidthOperation,LineWidthSubtractValue,"
        "LineWidthDivideValue,LineWidthRemainCoreLine,VectorAddVertexByLineWidth,LineWidthSmoothLengthValue)"
        "VALUES(4,350,1,1,2,.86,1,1,36);");
    auto original = read_file(path);
    auto result = sut::read_collection(path, true, 254);
    auto find = [&](Tool tool) -> const auto& {
        auto it = std::ranges::find_if(result.tools, [&](const auto& t) { return t.recipe->tool == tool; });
        if (it == result.tools.end())
            throw std::runtime_error("correction imported to wrong family");
        return it->correction;
    };
    require(result.brushes.empty() && result.tools.size() == 4 && original == read_file(path),
            "vector preset count or source changed");
    auto& s = std::get<LineSmoothToolSettings>(find(Tool::Smooth));
    auto& j = std::get<JointLineSettings>(find(Tool::Join));
    auto& p = std::get<LinePushSettings>(find(Tool::Push));
    auto& w = std::get<LineVolumeSettings>(find(Tool::Width));
    require(s.smooth_level == 4 && s.whole_line && s.pen_width_px == 92 && std::abs(s.pen_width_mm - 9.2) < 1e-6,
            "smooth input diameter or whole-line flag");
    require(j.pair_endpoints && j.gap_px == 7 && j.smooth_line && j.allow_different && j.simplify_level == 3,
            "a connect + simplify preset lost an enabled step");
    require(p.mode == LinePushMode::FixedFarEnd && p.area_px == 52 && p.pinch_level == 27 && p.pressure && p.connect &&
                p.add_vertex,
            "pinch hit radius, reach or endpoints");
    require(w.range.pen_width_px == 350 && w.range.sync_view_scale && w.type == 1 && w.sub_px == 2 && w.div == .86 &&
                w.keep_core && w.sampling == LineVolumeSettings::Sampling::Transition && w.transition_px == 36,
            "line width properties or range policy");
    exec("UPDATE Variant SET VectorPinchArea=10000000 WHERE VariantID=3;");
    refused([&] { sut::read_collection(path, true, 144); }, "out-of-range pinch accepted");
}
void drawing_materials(const fs::path& dir) {
    using namespace retas::studio;
    auto file = dir / "brush-forms.sut";
    sqlite3* raw{};
    require(sqlite3_open(utf8(file).c_str(), &raw) == SQLITE_OK, "material gesture database");
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    auto exec = [&](const char* sql) {
        require(sqlite3_exec(raw, sql, nullptr, nullptr, nullptr) == SQLITE_OK, "gesture rows");
    };
    exec("CREATE TABLE Node(NodeUuid BLOB,NodeName TEXT,NodeVariantID,NodeInputOp,NodeOutputOp,NodeRangeOp);"
         "CREATE TABLE Variant(VariantID,CompositeMode,BrushSize,FixedShapeKind,LineCurveKind);"
         "INSERT INTO Node VALUES(x'01','Eraser',1,12,12,0),(x'02','Oval',2,30,10,0),"
         "(x'03','Line',3,32,12,0),(x'04','Brush',4,10,10,0);"
         "INSERT INTO Variant VALUES(1,NULL,18,NULL,NULL),(2,0,7,1,NULL),(3,27,4,NULL,0),(4,27,9,NULL,NULL);");
    auto book = sut::read(file, true);
    auto path = dir / "gestures.msgpack";
    save_library(path, book);
    auto saved = read_library(path);
    for (auto* source : {&book, &saved}) {
        auto check = [&](const char* id, Form mode, bool erase, Composite blend) {
            auto row = std::ranges::find(*source, id, &Preset::id);
            require(row != source->end() && row->initial_input == mode && row->eraser_tool == erase &&
                        row->style->blend == blend,
                    "material source family conflated with compositing");
        };
        check("csp-01", Form::Brush, true, Composite::Erase);
        check("csp-02", Form::Ellipse, false, Composite::Normal);
        check("csp-03", Form::Line, true, Composite::Erase);
        check("csp-04", Form::Brush, false, Composite::Erase);
    }
    exec("UPDATE Node SET NodeInputOp=50 WHERE NodeVariantID=3;");
    refused([&] { sut::read(file, true); }, "seed silently substituted for an unsupported material gesture");
}
void user_layout(const fs::path& dir) {
    using namespace retas::studio;
    auto path = dir / "layout-tools.sut";
    sqlite3* raw{};
    require(sqlite3_open(utf8(path).c_str(), &raw) == SQLITE_OK, "layout subtool database");
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    auto execute = [&](const char* statement) {
        require(sqlite3_exec(raw, statement, nullptr, nullptr, nullptr) == SQLITE_OK, "layout tool fixture");
    };
    execute("CREATE TABLE Node(NodeUuid BLOB, NodeName TEXT, NodeVariantID, NodeInputOp, NodeOutputOp);"
            "CREATE TABLE Variant(VariantID,LayerMoveTarget,LayerMoveTone,LayerMoveGrid,TextLayoutCircularEnabled,"
            "TextLayoutCircularDirection,TextLayoutCircularRadius,TextLayoutCircularJustify,TextFontSize,"
            "SpuitReferType,SpuitNotReferDraft,SpuitNotReferLocked);"
            "INSERT INTO Node VALUES(x'02','Grid',1,40,40),(x'03','Dots',2,40,40),(x'04','Circular',3,70,70),"
            "(x'05','Sample',4,41,41),(x'06','Layer',5,40,40);"
            "INSERT INTO Variant VALUES(1,2,0,0,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL),"
            "(2,NULL,1,0,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL),"
            "(3,NULL,NULL,NULL,1,1,137.5,1,14,NULL,NULL,NULL),"
            "(4,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,1,1,1),"
            "(5,0,1,0,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL);");
    auto book = sut::read_collection(path, true, 200);
    auto cfg = [&](Output kind) -> ProcessSettings {
        for (auto& t : book.tools)
            if (t.settings.output == kind)
                return t.settings;
        throw std::runtime_error("layout action mapped to the wrong output");
    };
    require(book.tools.size() == 5 && cfg(Output::GridMove).input == Form::Drag &&
                cfg(Output::ToneMove).input == Form::Drag && cfg(Output::LayerMove).input == Form::Drag,
            "move target did not take precedence over old flags");
    auto arc = cfg(Output::CircularText);
    require(arc.input == Form::Point && arc.view.arc.radius == 138 && arc.view.arc.inward && arc.view.arc.justify &&
                arc.view.text_size == 14,
            "circular text lost typing or arc settings");
    auto pick = cfg(Output::PickFiltered);
    require(pick.omit_draft && pick.omit_locked && !pick.omit_text, "eyedropper filter flags");
    execute("UPDATE Variant SET TextLayoutCircularRadius=-1 WHERE VariantID=3;");
    refused([&] { sut::read_collection(path, true, 144); }, "negative circular radius accepted");
    execute("UPDATE Variant SET TextLayoutCircularRadius=100 WHERE VariantID=3;"
            "UPDATE Variant SET LayerMoveTarget=3 WHERE VariantID=1;");
    refused([&] { sut::read_collection(path, true, 144); }, "unknown move target silently moved a layer");
}
void operations(const fs::path& dir) {
    auto path = dir / "regions.sut";
    sqlite3* raw{};
    require(sqlite3_open(utf8(path).c_str(), &raw) == SQLITE_OK, "subtool db");
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    require(
        sqlite3_exec(
            raw,
            "CREATE TABLE Node(NodeUuid BLOB, NodeName TEXT, NodeVariantID INTEGER, NodeInputOp, NodeOutputOp, NodeRangeOp);"
            "CREATE TABLE Variant(VariantID, BrushSize, CompositeMode, FillReferMultiLayer, FillReferLayerType,"
            "CloseFillReferColorType, FillUseCloseGap, FillCloseGap, FillNotReferCurrent, FillUseExpand, FillExpandLength,"
            "FillColorMargin, FillNotReferLocked, SelectCreateType);"
            "INSERT INTO Node VALUES(x'0102','Region 1',7,31,51,51),(x'0304','Region 2',8,31,20,0),"
            "(x'0506','Region 3',9,10,51,51),(x'0708','Pixel',10,14,14,0);"
            "INSERT INTO Variant VALUES(7,NULL,0,1,2,9,1,20.,1,0,17.,20.,1,NULL),"
            "(8,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,2),"
            "(9,43.,27,1,1,9,1,4.,1,1,-1.,0.,1,NULL),(10,NULL,0,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL);",
            nullptr, nullptr, nullptr) == SQLITE_OK,
        "write operation fixtures");
    auto original = read_file(path);
    auto result = sut::read_collection(path, true, 144);
    require(result.brushes.empty() && result.tools.size() == 4, "non-brush import became a round brush");
    auto find = [&](std::string_view id) -> const auto& {
        auto it = std::ranges::find(result.tools, id, &sut::RegisteredTool::id);
        if (it == result.tools.end())
            throw std::runtime_error("lost registered id");
        return it->settings;
    };
    using namespace retas::studio;
    auto& a = find("csp-0102");
    require(a.input == Form::Lasso && a.output == Output::Underpaint && a.source == FillSource::Selected &&
                a.closed == ClosedTarget::Silhouette && a.area == AreaRule::Enclosed && a.gap == 20 && a.grow == 0 &&
                a.tolerance == 51 && a.omit_locked && a.omit_self,
            "enclose source or dormant growth");
    auto& b = find("csp-0304");
    require(b.input == Form::Lasso && b.output == Output::Select && b.area == AreaRule::Direct && b.combine == 2,
            "same lasso gesture lost selection behaviour");
    auto& c = find("csp-0506");
    require(c.input == Form::Brush && c.diameter == 43 && c.erase && c.output == Output::EraseClosed && c.grow == -1 &&
                c.source == FillSource::References,
            "eraser or units");
    require(find("csp-0708").diameter == 1 && read_file(path) == original, "dot defaults or imported original changed");
    require(sqlite3_exec(raw, "UPDATE Node SET NodeRangeOp=88 WHERE NodeVariantID=7;", nullptr, nullptr, nullptr) ==
                SQLITE_OK,
            "range fixture");
    refused([&] { sut::read_collection(path, true, 144); }, "unknown range was silently discarded");
}
void exchange(const fs::path& dir, std::span<char*> input) {
    auto roundtrip = [&](const sut::RegisteredTool& tool, const fs::path& path) {
        auto bytes = sut::encode(tool, 200.);
        write_file_atomic(path, bytes);
        auto data = sut::read_collection(path, false, 200.);
        if (tool.style) {
            require(data.brushes.size() == 1 && data.tools.empty(), "exported drawing did not load as a brush");
            const auto& item = data.brushes.front();
            const auto& a = *item.style;
            const auto& b = *tool.style;
            require(item.title == tool.title && a.size == b.size && a.blend == b.blend &&
                        a.tips.size() == b.tips.size() && bool(a.paper) == bool(b.paper) &&
                        a.dual_enabled == b.dual_enabled,
                    "subtool settings lost on round trip");
            if (tool.visible)
                require(item.source && item.source->visible == tool.visible, "property visibility lost");
            if (b.dual && b.dual_enabled)
                require(a.dual && a.dual->size == b.dual->size &&
                            a.dual->control(Channel::Size).flags == b.dual->control(Channel::Size).flags,
                        "second brush size or pressure was lost");
            for (std::size_t i = 0; i < b.tips.size(); i++)
                require(a.tips[i]->pixels == b.tips[i]->pixels, "changed brush tip");
            if (b.paper)
                require(a.paper->pixels == b.paper->pixels, "changed texture pixels");
        } else {
            require(data.tools.size() == 1 && data.brushes.empty(), "tool exported as brush");
            const auto& item = data.tools.front();
            const auto& a = item.settings;
            const auto& b = tool.settings;
            require(item.title == tool.title && a.input == b.input && a.output == b.output && a.area == b.area,
                    "exported the wrong input/output operation");
            if (b.area == AreaRule::Enclosed)
                require(a.closes() == b.closes() && a.expands() == b.expands() && a.grow == b.grow && a.gap == b.gap &&
                            a.dormant_grow == b.dormant_grow && a.closed == b.closed && a.source == b.source,
                        "enclosed region changed during exchange");
        }
        return data;
    };
    for (auto name : {"view/filtered", "studio/pickLayer/pick"}) {
        auto* info = recipe(name);
        require(info, "missing picking output");
        sut::RegisteredTool sample{"pick", "Pick", info, ProcessSettings::from(*info)};
        sample.settings.omit_text = sample.settings.omit_locked = sample.settings.omit_draft = true;
        sample.settings.omit_paper = false;
        sample.settings.omit_balloons = info->tool == Tool::Dropper;
        const auto reloaded = roundtrip(sample, dir / "pick.sut").tools.at(0).settings;
        require(reloaded.omit_text && reloaded.omit_locked && reloaded.omit_draft && !reloaded.omit_paper &&
                    reloaded.omit_balloons == sample.settings.omit_balloons,
                "layer exclusions changed during exchange");
    }
    {
        auto* r = recipe("native/smooth");
        sut::RegisteredTool correction{"correct", "Correct", r, ProcessSettings::from(*r)};
        correction.correction.emplace<LineSmoothToolSettings>();
        auto& v = correction.settings.parameters;
        v.simplify = false;
        v.delete_short = true;
        v.short_length = {2.5, 2};
        v.convert_curves = true;
        v.convert_kind = 3;
        auto read = roundtrip(correction, dir / "convert.sut").tools.at(0);
        auto& result = read.settings.parameters;
        require(!result.simplify && result.convert_curves && result.convert_kind == 3 && result.delete_short &&
                    result.short_length == v.short_length,
                "conversion-only tool lost its functions");
    }
    {
        auto* r = recipe("studio/redraw/line");
        sut::RegisteredTool redraw{"redraw", "Redraw", r, ProcessSettings::from(*r)};
        auto& v = redraw.settings.parameters;
        v.redraw_snap = false;
        v.redraw_level = 13;
        v.simplify = true;
        v.redraw_ends = 1;
        v.redraw_connect = true;
        auto result = roundtrip(redraw, dir / "redraw.sut").tools.at(0).settings.parameters;
        require(result.simplify && !result.redraw_snap && result.redraw_level == 13 && result.redraw_ends == 1 &&
                    result.redraw_connect,
                "redraw tool flags changed");
    }
    auto style = std::make_shared<Style>();
    auto tool = sut::drawing_tool({"qa", "STAR QA Pen", style});
    style->size = 19.5;
    style->opacity = .74;
    style->aa = 2;
    style->stabilization = 12;
    auto& control = style->control(Channel::Size);
    control.flags = 16 | 32;
    control.tilt_min = 1;
    control.tilt_max = 4.33;
    control.tilt.points = {{0., 1.}, {.25, .8}, {1., 0.}};
    control.minimum = .15;
    control.pressure.points = {{0., 0.}, {.4, .58}, {1., 1.}};
    tool.initial_style = std::make_shared<const Style>(*style);
    tool.visible = std::vector<unsigned>{1000, 10, 20, 1030, 40};
    auto active = roundtrip(tool, dir / "star-pen.sut").brushes.front();
    require(active.style->opacity == .74 && active.style->stabilization == 12 &&
                active.style->control(Channel::Size).pressure.points.size() == 3 &&
                active.style->control(Channel::Size).minimum == .15 &&
                active.style->control(Channel::Size).tilt_max == 4.33 &&
                active.style->control(Channel::Size).tilt_min == 1 &&
                active.style->control(Channel::Size).tilt.value(1) == 0,
            "pressure or opacity round trip");
    auto second = std::make_shared<Style>();
    second->size = 13.25;
    second->thickness = .53;
    second->control(Channel::Size) = control;
    second->control(Channel::Size).tilt_max = 10.;
    style->dual_enabled = true;
    style->dual = second;
    style->size = 31.;
    tool.title = "STAR QA Dual";
    auto both = roundtrip(tool, dir / "star-dual.sut").brushes.front();
    require(both.style->dual && both.style->control(Channel::Size).tilt_max == 4.33 &&
                both.style->dual->control(Channel::Size).tilt_max == 10.,
            "independent tilt ceilings lost on SUT export");
    require(both.initial_style && both.initial_style->size == 19.5 && !both.initial_style->dual_enabled,
            "lost initial brush");
    auto* region = recipe("studio/fillRegion/closed");
    sut::RegisteredTool area{"closed", "STAR QA Region", region, ProcessSettings::from(*region)};
    area.settings.gap = 8;
    area.settings.grow = 17;
    area.settings.expand_region(false);
    roundtrip(area, dir / "star-region.sut");
    std::size_t count = 0;
    for (auto name : input) {
        auto file = path_of(name);
        auto source = read_file(file);
        auto source_tools = sut::read_collection(file, false, 200.);
        auto exercise_tool = [&](sut::RegisteredTool loaded) {
            std::cout << "Exchange " << utf8(file.filename()) << std::endl;
            auto id = std::to_string(++count);
            loaded.title = "STAR QA " + id;
            if (loaded.style) {
                auto edited = std::make_shared<Style>(*loaded.style);
                edited->size = 24.5;
                edited->stabilization = 9;
                loaded.style = edited;
            } else if (loaded.settings.area == AreaRule::Enclosed)
                loaded.settings.gap = 12;
            roundtrip(loaded, dir / ("star-imported-" + id + ".sut"));
        };
        if (!source_tools.brushes.empty()) {
            Temporary catalog;
            save_library(catalog.path / "tools.msgpack", source_tools.brushes);
            for (const auto& item : read_library(catalog.path / "tools.msgpack"))
                exercise_tool(sut::drawing_tool(item));
        }
        for (const auto& item : source_tools.tools)
            exercise_tool(item);
        require(read_file(file) == source, "source changed during exchange");
    }
}
void ruler_exchange(const fs::path& dir) {
    // The native menu displays two later-added curve types before the
    // radial and concentric tools. Check the actual wire ids independently.
    const std::array cases{"studio/ruler/parallel",     "studio/ruler/radial", "studio/ruler/radialCurve",
                           "studio/ruler/circle",       "studio/ruler/guide",  "studio/ruler/parallelCurve",
                           "studio/ruler/multipleCurve"};
    for (int k = 0; k < int(cases.size()); ++k) {
        const auto* r = recipe(cases[k]);
        require(r, "unknown ruler recipe");
        sut::RegisteredTool tool{"ruler", "Ruler", r, ProcessSettings::from(*r)};
        tool.settings.parameters.ruler_step = 15;
        tool.settings.parameters.special_curve = 2;
        auto path = dir / ("ruler-" + std::to_string(k) + ".sut");
        write_file_atomic(path, sut::encode(tool, 200));
        sqlite3* ptr = nullptr;
        auto code = sqlite3_open_v2(utf8(path).c_str(), &ptr, SQLITE_OPEN_READONLY, nullptr);
        std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(ptr, sqlite3_close);
        require(code == SQLITE_OK, "ruler database");
        sqlite3_stmt* raw = nullptr;
        code = sqlite3_prepare_v2(
            ptr,
            "SELECT SpecialRulerKind,SpecialRulerLockAngleStep,SpecialRulerCurveKind "
            "FROM Node n JOIN Variant v ON n.NodeVariantID=v.VariantID WHERE NodeInputOp=91 AND NodeOutputOp=91",
            -1, &raw, nullptr);
        std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(raw, sqlite3_finalize);
        require(code == SQLITE_OK && sqlite3_step(raw) == SQLITE_ROW && sqlite3_column_int(raw, 0) == k &&
                    sqlite3_column_int(raw, 1) == 15 && sqlite3_column_int(raw, 2) == 2,
                "special ruler menu order leaked into SUT");
        auto reopened = sut::read_collection(path, false, 200.);
        require(reopened.tools.size() == 1 && reopened.tools[0].recipe == r,
                "special ruler imported as the wrong tool");
    }
}
void compare(const fs::path& dir, const fs::path& expected, std::span<char*> input) {
    auto converted = read_library(expected);
    Library actual;
    for (const auto* name : input) {
        auto file = path_of(name);
        auto source = read_file(file);
        auto raw = sut::read(file, false);
        auto ready = sut::read(file, true);
        require(raw.size() == ready.size() && read_file(file) == source, "import changed the source");
        for (std::size_t i = 0; i < raw.size(); ++i) {
            auto& p = raw[i];
            const auto& t = *p.style;
            require(ready[i].style->blend == (t.blend == Composite::Multiply ? Composite::Normal : t.blend),
                    "the normalization choice changed an unrelated blend mode");
            std::cout << p.title << "  size=" << t.size << " blend=" << unsigned(t.blend) << " tips=" << t.tips.size()
                      << " paper=" << bool(t.paper) << std::endl;
            actual.push_back(p);
        }
    }
    require(converted.size() == actual.size(), "preset count");
    for (auto& brush : actual) {
        auto match = std::ranges::find(converted, brush.id, &Preset::id);
        require(match != converted.end(), "unexpected SUT identity");
        save_library(dir / "actual.msgpack", {brush});
        save_library(dir / "expected.msgpack", {*match});
        require(read_file(dir / "actual.msgpack") == read_file(dir / "expected.msgpack"),
                "native and external importer disagree");
    }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        Temporary dir;
        choose_catalog(dir.path);
        for (unsigned channels : {0u, 1u, 3u})
            embedded_material(dir.path, channels);
        embedded_material(dir.path, 0, true);
        exercise(dir.path);
        gradient_file(dir.path);
        drawing_materials(dir.path);
        user_layout(dir.path);
        operations(dir.path);
        corrections(dir.path);
        ruler_exchange(dir.path);
        exchange(dir.path, {});
        if (argc > 2 && std::string_view(argv[1]) == "--roundtrip") {
            exchange(path_of(argv[2]), {argv + 3, std::size_t(argc - 3)});
        } else if (argc > 2 && std::string_view(argv[1]) == "--tools") {
            for (int i = 2; i < argc; ++i) {
                auto entry = sut::read_collection(path_of(argv[i]), true, 200.);
                std::cout << entry.tools.size() << " routed subtools, " << entry.brushes.size() << " material brushes"
                          << std::endl;
                for (auto& item : entry.tools) {
                    run_gradient(item);
                    auto& s = item.settings;
                    std::cout << item.recipe->id << " input=" << input_name(s.input) << " source=" << unsigned(s.source)
                              << " target=" << unsigned(s.closed) << " gap=" << s.gap << " grow=" << s.grow
                              << " tolerance=" << s.tolerance << "\n";
                }
            }
        } else if (argc > 2)
            compare(dir.path, path_of(argv[1]), {argv + 2, std::size_t(argc - 2)});
        std::cout << "Brush import, normalization, dynamics and source preservation passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
