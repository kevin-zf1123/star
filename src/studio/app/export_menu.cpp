#include "app.hpp"

namespace retas::studio {
ui::MenuItem App::export_menu(bool ready) const {
    const bool free = ready && !exporting.valid() && !gesture && !dialog;
    const bool art = free && project.active_id() && !project.blank();
    const bool sheet = free && project.sheet();
    const bool frames = free && recording && recording->ready() && (recording->count() || recording->waiting());
    ui::MenuItem root{tr("export.menu"), {}, {}, art || sheet || frames};
    auto item = [&](std::string label, std::string id, bool enabled, std::string shortcut = {}) {
        if (!shortcut.empty()) {
            shortcut = keys.key_for(shortcut);
            if (shortcut == tr("input.unassigned"))
                shortcut.clear();
        }
        root.children.push_back({std::move(label), "EXPORT/" + id, std::move(shortcut), enabled});
    };
    item("JPEG…", "jpg", art);
    item("PNG…", "png", art, "STUDIO_EXPORT_PNG");
    item("TIFF…", "tiff", art);
    item("TGA…", "tga", art);
    item(tr("export.still"), "still", art);
    root.children.emplace_back();
    item("PSD…", "psd", art);
    item("CLIP…", "clip", art, "STUDIO_EXPORT_CLIP");
    item("DGA…", "dga", art);
    root.children.emplace_back();
    item("GIF…", "gif", sheet);
    item(tr("export.video"), "video", sheet || frames, "STUDIO_EXPORT_MOVIE");
    item(tr("export.series"), "series", free && !project.drawings().empty(), "FILE_EXPORT_FINISH");
    item("WebP…", "webp", sheet);
    item("APNG…", "apng", sheet);
    item(tr("export.toonz"), "toonz", sheet);
    auto& temporal = root.children.emplace_back();
    temporal.title = tr("export.timeline");
    temporal.enabled = sheet;
    for (auto format : {"CSV", "XDTS", "ATS", "SXF"})
        temporal.children.push_back({std::string(format) + "…", std::string("EXPORT/timing/") + format, {}, sheet});
    root.children.emplace_back();
    item(tr("cut.export"), "project", sheet && art, "STUDIO_EXPORT_CUT");
    return root;
}
}  // namespace retas::studio
