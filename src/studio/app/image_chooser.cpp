#include "app.hpp"
#include <algorithm>
#include <utility>
#ifdef __ANDROID__
#include "../../platform/android.hpp"
#include <cstdlib>
#include <nlohmann/json.hpp>
#endif

namespace retas::studio {
using ui::Id;
using ui::Kind;
using ui::Rect;
using ui::Widget;

bool App::ImageChooser::multiple() const {
    return type == PickContent::Images || type == PickContent::Gallery || type == PickContent::Files ||
           type == PickContent::FilesAndFolders;
}

bool App::ImageChooser::folders() const {
    return type == PickContent::Gallery || type == PickContent::FilesAndFolders || type == PickContent::Source ||
           type == PickContent::Document;
}

bool App::ImageChooser::pictures() const {
    return type != PickContent::Document && type != PickContent::Files && type != PickContent::FilesAndFolders;
}

void App::choose_image(PickContent type, PickHandler apply) {
    if (dialog || image_chooser || gesture || !apply)
        return;
    auto& s = scene();
    auto anchor = s.focused();
    if (!anchor || !s.contains(anchor) || s.get(anchor).kind != Kind::Button)
        anchor = 0;
    const auto surface = anchor ? s.surface_of(anchor) : pointer_surface;
    const auto at = last_pointer.value_or(ui::Point{s.viewport().w / 2, s.viewport().h / 2});
    const auto origin = anchor ? s.bounds(anchor) : ui::Rect{at.x, at.y, 1, 1};
    drop_target_since = Clock::now();
    image_chooser.emplace(ImageChooser{type, std::move(apply), project_serial, anchor, surface, origin});
    close_deck();
    rebuild = true;
}

void App::close_image_chooser() {
    drop_target_since = Clock::now();
    image_chooser.reset();
#ifdef __ANDROID__
    try {
        android::image_target({});
    } catch (const std::exception&) {
        // The Activity can disappear while a document callback is queued.
        // Its target is no longer polled after releasing the workspace.
    }
    picker_workspace.reset();
#endif
    rebuild = true;
}

void App::image_chooser_panel() {
    auto& picker = *image_chooser;
    auto close = [this] {
        if (!dialog)
            close_image_chooser();
    };
    if (picker.serial != project_serial) {
        close();
        return;
    }
    auto& s = scene();
    if (picker.anchor && s.contains(picker.anchor)) {
        picker.origin = s.bounds(picker.anchor);
        picker.surface = s.surface_of(picker.anchor);
    }
    auto screen = window->safe_area().clipped(s.viewport());
    if (screen.empty())
        screen = s.viewport();
    if (picker.surface) {
        auto found = panels.detached.find(picker.surface);
        if (found != panels.detached.end() && found->second.w >= 294 && found->second.h >= 230)
            screen = s.viewport(picker.surface);
        else {
            if (found != panels.detached.end()) {
                picker.origin.x += found->second.x;
                picker.origin.y += found->second.y;
            }
            picker.surface = 0;
        }
    }
    screen = screen.inset(6);
    const auto w = std::min(369.f, screen.w), h = std::min(211.f, screen.h);
    if (w < 208 || h < 160) {
        close();
        return;
    }
    const auto origin = picker.origin;
    const float above = origin.y - screen.y - 6;
    const float below = screen.y + screen.h - origin.y - origin.h - 6;
    const float y = below >= h || below >= above ? origin.y + origin.h + 6 : origin.y - 6 - h;
    const Rect box{std::clamp(origin.x + (origin.w - w) * .5f, screen.x, screen.x + (screen.w - w)),
                   std::clamp(y, screen.y, screen.y + (screen.h - h)), w, h};
#ifdef __ANDROID__
    try {
        if (!picker_workspace) {
            const auto folder = fs::temp_directory_path() / ("STAR-Pick-" + Production::new_id());
            if (!fs::create_directory(folder))
                throw std::runtime_error("picture.noAccess");
            picker_workspace = std::shared_ptr<fs::path>(new fs::path(folder), [](auto path) {
                std::error_code ignored;
                fs::remove_all(*path, ignored);
                delete path;
            });
        }
        android::image_target(utf8(*std::static_pointer_cast<fs::path>(picker_workspace)), box.x / s.viewport().w,
                              box.y / s.viewport().h, (box.x + box.w) / s.viewport().w,
                              (box.y + box.h) / s.viewport().h, picker.multiple(), picker.folders(), picker.pictures());
    } catch (const std::exception&) {
        picker.issue = tr("picture.noAccess");
    }
#endif
    const auto theme = ui::palette(s.theme());
    Widget pop{ImageFlyout, 0, Kind::Modal, box, 640};
    pop.surface = picker.surface;
    pop.plain = true;
    pop.radius = 16;
    pop.translucent = preferences_.placement != GlassPlacement::Off;
    if (pop.translucent)
        pop.paint = [theme](auto& p, Rect r) {
            auto base = theme.panel;
            base.a = .61f;
            p.box(r.inset(1), base, 15);
        };
    pop.on_event = [close, box](auto&, auto, const ui::Event& e) {
        if (e.type == ui::Input::Dismiss || (e.type == ui::Input::Down && !box.contains(e.position)))
            close();
    };
    put(std::move(pop));
    label(ImageTitle, ImageFlyout, {15, 6, w - 60, 31},
          tr(picker.pictures()                      ? "picture.source"
             : picker.type == PickContent::Document ? "picture.document"
                                                    : "picture.import"),
          16);
    icon(ImageClose, ImageFlyout, {w - 40, 4, 34, 34}, Glyph::Close, tr("dialogs.cancel"), close);
    const auto hint = tr(picker.folders() ? (picker.multiple() ? "picture.folders" : "picture.oneSource")
                                          : (picker.multiple() ? "picture.many" : "picture.only"));
    Widget zone{ImageDrop, ImageFlyout, Kind::Button, {12, 42, w - 24, h - 103}};
    zone.plain = true;
    zone.radius = 12;
    zone.accessible_name = tr("picture.choose") + "  " + hint;
    zone.paint = [this, theme, hint](auto& painter, Rect r) {
        if (!image_chooser)
            return;
        auto tint = theme.accent;
        tint.a = .10f;
        auto outline = theme.accent;
        outline.a = .46f;
        painter.box(r, tint, 11, outline, 1);
        if (r.h >= 84)
            glyph(painter, {r.x, r.y + 6, r.w, r.h - 61}, Glyph::ImportIn, theme.accent, 26);
        painter.text({r.x + 4, r.y + r.h - 53, r.w - 8, 24}, tr("picture.choose"), theme.ink, 15, ui::Align::Center);
        const auto& issue = image_chooser->issue;
        painter.text({r.x + 4, r.y + r.h - 30, r.w - 8, 22}, issue.empty() ? hint : issue,
                     issue.empty() ? theme.secondary : theme.ink, 12, ui::Align::Center);
    };
    zone.on_event = [this](auto&, Id, const ui::Event& event) {
        if (event.type == ui::Input::Action)
            image_dialog(ImageFiles);
    };
    put(std::move(zone));
    std::vector<std::pair<Id, std::string>> sources;
#ifdef RETAS_MOBILE
    sources.emplace_back(ImagePhotos, tr("picture.getPhotos"));
#endif
    sources.emplace_back(ImageFiles, tr("picture.getFiles"));
    if (picker.folders())
        sources.emplace_back(ImageFolder, tr("picture.getFolder"));
    const float step = (w - 18) / float(sources.size());
    float left = 12;
    for (const auto& [id, text] : sources) {
        button(
            id, ImageFlyout, {left, h - 50, step - 6, 39}, text, [this, id] { image_dialog(id); }, id == ImageFiles,
            !dialog);
        left += step;
    }
    // Keep the whole card as the target, including the buttons. Only a
    // native file drag paints the blue input boundary.
    Widget mask{ImageHighlight, ImageFlyout, Kind::Group, {0, 0, w, h}, 3};
    mask.hit_test = [](auto, auto) { return false; };
    mask.paint = [this, hint](auto& painter, Rect r) {
        if (!image_chooser || !image_chooser->dragging)
            return;
        const auto inside = image_chooser->inside;
        const auto blue = ui::Color::rgb(0x226de0);
        auto fill = blue;
        fill.a = inside ? 1.f : .23f;
        painter.box(r.inset(1), fill, 15, blue, 2);
        if (inside) {
            const auto white = ui::Color::rgb(0xffffff);
            glyph(painter, {r.x, r.y + r.h * .5f - 57, r.w, 42}, Glyph::ImportIn, white, 34);
            painter.text({r.x, r.y + r.h * .5f - 10, r.w, 30}, tr("picture.here"), white, 17, ui::Align::Center);
            painter.text({r.x, r.y + r.h * .5f + 19, r.w, 28}, hint, white, 13, ui::Align::Center);
        }
    };
    put(std::move(mask));
}

void App::chooser_drop(ui::DroppedFile file) {
    if (dialog || !image_chooser || !scene().contains(ImageFlyout))
        return;
    auto& picker = *image_chooser;
    const auto hit = file.surface == picker.surface && scene().bounds(ImageFlyout).contains(file.position);
    using Phase = ui::DroppedFile::Phase;
    if (file.phase != Phase::File) {
        const bool active = file.phase == Phase::Hover;
        if (picker.dragging != active || picker.inside != (active && hit)) {
            picker.dragging = active;
            picker.inside = active && hit;
            scene().invalidate(ImageHighlight);
        }
        if (!active)
            picker.pending.clear();
        return;
    }
    picker.dragging = picker.inside = false;
    scene().invalidate(ImageHighlight);
    if (!hit || file.index == 0)
        picker.pending.clear();
    if (!hit)
        return;
    if (!picker.multiple() && file.count > 1) {
        picker.issue = tr(picker.folders() ? "picture.oneSource" : "picture.only");
        scene().invalidate(ImageDrop);
        return;
    }
    if (file.index != picker.pending.size() || file.index >= file.count)
        return;
    picker.pending.push_back({std::move(file.path), std::move(file.temporary)});
    if (file.index + 1 == file.count)
        image_selection(std::exchange(picker.pending, {}));
}

void App::image_selection(std::vector<ui::PickedPhoto> items) {
    dialog = false;
    rebuild = true;
    if (!image_chooser)
        return;
    auto& picker = *image_chooser;
    if (picker.serial != project_serial) {
        close_image_chooser();
        return;
    }
    if (items.empty())
        return;
    if (!picker.multiple() && items.size() != 1) {
        picker.issue = tr(picker.folders() ? "picture.oneSource" : "picture.only");
        return;
    }
    struct Selected {
        fs::path path;
        std::shared_ptr<void> lease;
        bool folder;
    };
    std::vector<Selected> selected;
    for (auto& item : items) {
        auto path = path_of(item.path);
        std::error_code ec;
        const auto type = fs::status(path, ec);
        const bool folder = fs::is_directory(type);
        if (ec || (!folder && !fs::is_regular_file(type)))
            picker.issue = tr("picture.noAccess");
        else if (folder && !picker.folders())
            picker.issue = tr(picker.multiple() ? "picture.noFolder" : "picture.only");
        else if (picker.pictures() && !folder && !media::image_extension(path))
            picker.issue = tr("reference.unsupported");
        else {
            // A project with an exposure sheet may read its companions long
            // after open() returns. A provider's leased copy cannot be the
            // document's save target.
            if (picker.type == PickContent::Document && item.temporary &&
                (folder || (!media::image_extension(path) && ascii_lower(utf8(path.extension())) != ".sut"))) {
#ifdef __ANDROID__
                // SAF already copied this selection into a unique, private
                // group. Move only those copies into the usual Imports area.
                if (const auto* home = std::getenv("HOME");
                    home && *home && picker_workspace && item.temporary == picker_workspace &&
                    path.parent_path().parent_path() == *std::static_pointer_cast<fs::path>(picker_workspace)) {
                    const auto imports = fs::path(home) / "Documents" / "Imports";
                    const auto group = imports / ("item-" + Production::new_id());
                    fs::create_directories(imports, ec);
                    if (!ec && fs::create_directory(group, ec)) {
                        auto stored = group / path.filename();
                        fs::rename(path, stored, ec);
                        if (!ec) {
                            selected.push_back({std::move(stored), {}, folder});
                            continue;
                        }
                        std::error_code ignored;
                        fs::remove(group, ignored);
                    }
                    picker.issue = tr("picture.noAccess");
                    continue;
                }
#endif
                picker.issue = tr("reference.use_picker");
                continue;
            }
            selected.push_back({std::move(path), std::move(item.temporary), folder});
        }
    }
    if (selected.empty())
        return;
    auto apply = std::move(picker.handler);
    close_image_chooser();
    try {
        for (auto& item : selected)
            apply(std::move(item.path), std::move(item.lease), item.folder);
        if (items.size() != selected.size())
            message(tr("browser.photo_failed") + std::to_string(items.size() - selected.size()));
    } catch (const std::exception& error) {
        message(tr(error.what()));
    }
}

void App::image_dialog(Id id) {
    if (!image_chooser || dialog)
        return;
    auto& picker = *image_chooser;
    picker.issue.clear();
    picker.dragging = picker.inside = false;
    dialog = rebuild = true;
    try {
#ifdef __ANDROID__
        if (id != ImageFiles || picker.type != PickContent::Document) {
            android::choose_images(id == ImageFolder ? 2 : id == ImagePhotos ? 0 : 1);
            return;
        }
#endif
        auto deliver = [this](auto choices) { image_selection(std::move(choices)); };
        if (id == ImagePhotos)
            window->open_photos(deliver, picker.multiple());
        else if (id == ImageFiles && picker.multiple())
            window->open_files(deliver);
        else {
            auto single = [this](std::string path) {
                if (path.empty())
                    image_selection({});
                else
                    image_selection({{std::move(path), {}}});
            };
            if (id == ImageFolder)
                window->open_folder(single);
            else
                window->open_file(single);
        }
    } catch (const std::exception& e) {
        dialog = false;
        if (image_chooser)
            image_chooser->issue = tr(e.what());
    }
}

#ifdef __ANDROID__
void App::poll_image_selection() {
    try {
        if (!image_chooser) {
            android::image_target({});
            picker_workspace.reset();
            return;
        }
        auto answer = android::picked_images();
        if (!answer)
            return;
        if (*answer == "over" || *answer == "enter" || *answer == "leave" || *answer == "loading") {
            image_chooser->dragging = *answer == "over" || *answer == "enter";
            image_chooser->inside = *answer == "over";
            if (*answer == "loading")
                dialog = true;
            if (scene().contains(ImageHighlight))
                scene().invalidate(ImageHighlight);
            return;
        }
        image_chooser->dragging = image_chooser->inside = false;
        std::vector<ui::PickedPhoto> items;
        for (auto& path : nlohmann::json::parse(*answer).get<std::vector<std::string>>())
            items.push_back({std::move(path), picker_workspace});
        image_selection(std::move(items));
    } catch (...) {
        if (!image_chooser)
            picker_workspace.reset();
        else
            image_selection({{}});
    }
}
#endif
}  // namespace retas::studio
