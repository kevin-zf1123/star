#include "clip_frames.hpp"

namespace retas::studio::media::clip_detail {
std::optional<AnimationPaper> read_frames(const ReaderState& source) {
    Query q(source.db, "SELECT * FROM Canvas ORDER BY MainId LIMIT 1");
    if (!q.step() || q.index("CropFrameOptionFlag") < 0)
        return {};
    const auto flags = q.integer("CropFrameOptionFlag");
    // Ordinary print trim marks share these columns with animation paper.
    if (!(flags & 0x10000))
        return {};
    const auto unit = q.integer("CropFrameUnitKind");
    const auto factor = unit == 0   ? 1.
                        : unit == 1 ? source.dpi / 2.54
                        : unit == 2 ? source.dpi / 25.4
                        : unit == 3 ? source.dpi
                        : unit == 5 ? source.dpi / 72.
                                    : 0.;
    if (!(factor > 0))
        return {};
    auto get = [&](const char* field) { return q.real(field) * factor; };
    AnimationPaper p;
    p.flags = static_cast<std::uint32_t>(flags) & ~0x3000u;
    p.drawing = (flags & 0x2000) != 0;
    p.action = (flags & 0x1000) != 0;
    p.show = q.integer("CropFrameShow", 1) != 0;
    p.show_action = q.integer("SafeFrameShow", p.action) != 0;
    p.drawing_width = get("CropFrameWidth");
    p.drawing_height = get("CropFrameHeight");
    p.width = get("CropFrameInnerWidth");
    p.height = get("CropFrameInnerHeight");
    if (!(p.width > 0 && p.height > 0)) {
        p.width = p.drawing_width;
        p.height = p.drawing_height;
    }
    p.offset_x = get("CropFrameInnerOffsetX");
    p.offset_y = get("CropFrameInnerOffsetY");
    p.anchor = unsigned(q.integer("CropFrameInnerOffsetBasePosition", 4));
    p.designation = unsigned(q.integer("CropFrameDesignationType", 1));
    const auto b = p.drawing_box();
    const auto dx = (source.w - b.width) * .5, dy = (source.h - b.height) * .5;
    const auto x = get("CropFrameCropOffsetX"), y = get("CropFrameCropOffsetY");
    p.margins = {dx + x, dy + y, dx - x, dy - y};
    p.safe = {get("CropFrameSafeMarginLeft"), get("CropFrameSafeMarginTop"), get("CropFrameSafeMarginRight"),
              get("CropFrameSafeMarginBottom")};
    if (!p.valid())
        return {};
    return p;
}
void write_frames(ClipStore& file, const std::optional<AnimationPaper>& paper, unsigned w, unsigned h) {
    if (!paper) {
        if (file.editing()) {
            Query check(file.db(), "SELECT * FROM Canvas LIMIT 0");
            if (check.index("CropFrameOptionFlag") >= 0)
                file.change("UPDATE Canvas SET CropFrameOptionFlag=0,CropFrameShow=0 "
                            "WHERE MainId=1 AND (CropFrameOptionFlag & 65536)!=0");
        }
        return;
    }
    const auto& p = *paper;
    if (!p.valid())
        throw std::invalid_argument("animationPaper.invalid");
    file.ensure("Canvas", {"CropFrameOptionFlag",
                           "CropFrameUnitKind",
                           "CropFrameWidth",
                           "CropFrameHeight",
                           "CropFrameDitch",
                           "CropFrameInnerWidth",
                           "CropFrameInnerHeight",
                           "CropFrameInnerOffsetX",
                           "CropFrameInnerOffsetY",
                           "CropFrameMergeDitch",
                           "CropFrameCropOffsetX",
                           "CropFrameCropOffsetY",
                           "CropFrameSafeMarginLeft",
                           "CropFrameSafeMarginTop",
                           "CropFrameSafeMarginRight",
                           "CropFrameSafeMarginBottom",
                           "CropFrameInnerOffsetBasePosition",
                           "CropFrameDesignationType",
                           "CropFrameShow",
                           "SafeFrameShow"});
    const auto flags = (p.flags & ~0x3000u) | 0x10000u | (p.action ? 0x1000u : 0) | (p.drawing ? 0x2000u : 0);
    const auto b = p.drawing_box();
    const double x = b.x + (b.width - w) * .5, y = b.y + (b.height - h) * .5;
    file.change("UPDATE Canvas SET CropFrameOptionFlag=?,CropFrameUnitKind=0,CropFrameWidth=?,CropFrameHeight=?,"
                "CropFrameDitch=CASE WHEN CropFrameDitch IS NULL THEN 0 ELSE CropFrameDitch END,"
                "CropFrameInnerWidth=?,CropFrameInnerHeight=?,"
                "CropFrameInnerOffsetX=?,CropFrameInnerOffsetY=?,"
                "CropFrameMergeDitch=CASE WHEN CropFrameMergeDitch IS NULL THEN 0 ELSE CropFrameMergeDitch END,"
                "CropFrameCropOffsetX=?,CropFrameCropOffsetY=?,CropFrameSafeMarginLeft=?,CropFrameSafeMarginTop=?,"
                "CropFrameSafeMarginRight=?,CropFrameSafeMarginBottom=?,CropFrameInnerOffsetBasePosition=?,"
                "CropFrameDesignationType=?,CropFrameShow=?,SafeFrameShow=? WHERE MainId=1",
                flags, b.width, b.height, p.width, p.height, p.offset_x, p.offset_y, x, y, p.safe[0], p.safe[1],
                p.safe[2], p.safe[3], p.anchor, p.designation, static_cast<int>(p.show),
                static_cast<int>(p.action && p.show_action));
    if (!file.editing()) {
        file.change(
            "UPDATE Project SET DefaultPageUseCropFrame=1,DefaultPageCropOptionFlag=?,DefaultPageCropWidth=?,"
            "DefaultPageCropHeight=?,DefaultPageCropDitch=0,DefaultPageCropInnerWidth=?,DefaultPageCropInnerHeight=?,"
            "DefaultPageCropInnerOffsetX=?,DefaultPageCropInnerOffsetY=?,DefaultPageCropMergeDitch=0,"
            "DefaultPageCropOffsetX=?,DefaultPageCropOffsetY=?,DefaultPageSafeMarginLeft=?,DefaultPageSafeMarginTop=?,"
            "DefaultPageSafeMarginRight=?,DefaultPageSafeMarginBottom=?",
            flags, b.width, b.height, p.width, p.height, p.offset_x, p.offset_y, x, y, p.safe[0], p.safe[1], p.safe[2],
            p.safe[3]);
    }
}
}  // namespace retas::studio::media::clip_detail
