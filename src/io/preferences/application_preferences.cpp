#include "retas/application_preferences.hpp"
#include <iomanip>
#include <sstream>

namespace retas {
ApplicationPreferences default_application_preferences(std::string folder, std::int32_t percent) {
    ApplicationPreferences p;
    for (const auto* key : {"VMFolderSetting",      "VMAllocateProcess",   "AutoSaveCel",        "AutoSaveScore",
                            "AutoSaveChart",        "UseCrossCursor",      "UseContextMenu",     "HideCursorOnDraw",
                            "DefaultScaleOnCreate", "RealCursorSize",      "ShowTapHole",        "ThickenTooThinLine",
                            "UseMmForTool",         "AntiAliasTempLine",   "RETASv5Compatible",  "ZoomOnMouseWheel",
                            "ScrollOutOfImage",     "ShrinkSelectOnPaste", "PasteToNewPlane",    "UseMouseMode",
                            "SpacekeyUsedHandtool", "CelWindowMonitor",    "MotionCheckMonitor", "PaperCount",
                            "PaperCurrent"})
        p[key] = std::int32_t(0);
    for (const auto* key : {"NewFileNumber", "IncrementFileNumber", "LoopClick", "PaintCheckRGB", "CopyPaintAndLine",
                            "InterlockWindowSize", "CScoreScrollEachLayer"})
        p[key] = std::int32_t(1);
    p["VMFolderPath"] = std::move(folder);
    p["VMAllocatePercent"] = percent;
    p["NewFileName"] = std::string("untitled");
    p["PaperCount"] = std::int32_t(4);
    p["PaperCurrent"] = std::int32_t(3);
    p["CelCompressLevel"] = std::int32_t(6);
    p["UndoCount"] = std::int32_t(10);
    p["UndoTime"] = 0.2;
    p["RasterDPI"] = 144.0;
    p["ColorTracePlaneNum"] = std::int32_t(3);
    p["GridOpacity"] = std::int32_t(50);
    const std::pair<const char*, std::uint64_t> colors[]{
        {"TransColor", 0xffffffffffff0000ull},       {"ModifyColor1", 0xffffffffffffcb20ull},
        {"ModifyColor2", 0xffffffffdea8ffffull},     {"ModifyColor3", 0xffffabe0ffffffffull},
        {"MainLineColor", 0xffff000000000000ull},    {"ColorTraceColor0", 0xffff00000000ffffull},
        {"ColorTraceColor1", 0xffff0000ffff0000ull}, {"ColorTraceColor2", 0xffffffff00000000ull},
        {"ColorTraceColor3", 0xffff0000ffffffffull}, {"ColorTraceColor4", 0xffffffff0000ffffull},
        {"ColorTraceColor5", 0xffffffffffff0000ull}, {"StandardFrameColor", 0xffff646464646464ull},
        {"CameraFrameColor", 0xffff919126262a2aull}, {"DrawFrameColor", 0xffffffff0000ffffull},
        {"GuideColor", 0xffffc8c864640000ull},       {"GridMainColor", 0xffff808080808080ull},
        {"GridSubColor", 0xffffc0c0c0c0c0c0ull}};
    for (const auto& [key, value] : colors)
        p[key] = value;
    return p;
}
ApplicationPreferences load_application_preferences(const std::filesystem::path& root, ApplicationPreferences current,
                                                    NativePreferenceEncoding encoding) {
    auto host = NativePreferenceHost::open(root, "PrefInfo", 1, encoding);
    if (!host)
        return current;
    std::uint64_t work{};
    for (auto& [key, value] : current) {
        const auto label = ascii(key);
        if (std::holds_alternative<std::string>(value)) {
            if (auto bytes = host->string_value(label, work))
                value = decode_native_preference_text(*bytes, encoding);
        } else {
            const auto found = host->lookup(label, std::holds_alternative<std::int32_t>(value) ? 4 : 8, work);
            if (found.status != PrefLookupStatus::Found)
                continue;
            if (std::holds_alternative<std::int32_t>(value))
                value = read_pref_i32(found.payload);
            else if (std::holds_alternative<std::uint64_t>(value))
                value = read_pref_u64(found.payload);
            else
                value = read_pref_f64(found.payload);
        }
    }
    host->close();
    return current;
}
void save_application_preferences(const std::filesystem::path& root, const ApplicationPreferences& values,
                                  NativePreferenceEncoding encoding) {
    const auto schema = default_application_preferences();
    // Validate and encode every field before opening the output owner.
    PrefArchive numbers, strings;
    for (const auto& [key, value] : values) {
        const auto field = schema.find(key);
        if (field == schema.end() || field->second.index() != value.index())
            throw std::invalid_argument("Unknown application preference or incorrect type: " + key);
        const auto label = ascii(key);
        if (const auto* s = std::get_if<std::string>(&value))
            strings.push_back({label, encode_native_preference_text(*s, encoding)});
        else if (const auto* n = std::get_if<std::int32_t>(&value))
            numbers.push_back({label, pref_i32_payload(*n)});
        else if (const auto* n = std::get_if<std::uint64_t>(&value))
            numbers.push_back({label, pref_u64_payload(*n)});
        else
            numbers.push_back({label, pref_f64_payload(std::get<double>(value))});
    }
    auto host = NativePreferenceHost::open(root, "PrefInfo", 2, encoding);
    for (const auto& r : numbers)
        host->append(r);
    for (const auto& r : strings)
        host->append_string(r.label, r.payload);
    host->close();
}
std::string next_document_name(ApplicationPreferences& p) {
    const auto prefix = std::get<std::string>(p.at("NewFileName"));
    auto& n = std::get<std::int32_t>(p.at("NewFileNumber"));
    const bool increment = std::get<std::int32_t>(p.at("IncrementFileNumber")) != 0;
    std::ostringstream name;
    name << prefix;
    if (n < 0)
        name << '-' << std::setfill('0') << std::setw(3) << -std::int64_t(n);
    else
        name << std::setfill('0') << std::setw(4) << n;
    if (increment && n < 9999)
        ++n;
    else if (!increment && n > -9999)
        --n;
    return name.str();
}
}  // namespace retas
