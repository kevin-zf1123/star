#include "app.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace retas::studio {
void App::select_reference() {
    if (checking.valid() || opening.valid() || dialog || gesture)
        return;
    dialog = true;
    window->open_file([this](std::string file) {
        dialog = false;
        if (file.empty())
            return;
        try {
            check_references(path_of(file));
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    });
}
void App::check_references(fs::path add) {
    if (checking.valid())
        return;
    std::vector<ReferenceUpdate> items;
    if (!add.empty()) {
        auto path = fs::absolute(add).lexically_normal();
        items.push_back({0, path, {utf8(path), 0, {}}, {}});
    } else {
        for (auto ref : project.references()) {
            const auto& d = project.drawing(ref.id);
            if (d.pinned && !d.watched_file.empty())
                items.push_back({ref.id, d.watched_file, d.available ? *d.available : *d.pinned, {}});
        }
    }
    if (items.empty())
        return;
    checking_serial = project_serial;
    checking = std::async(std::launch::async,
                          [items = std::move(items),
                           err1 = tr("references.filename_extension_does_not_match_the_drawing"),
                           err0 = tr("references.choose_a_dga_or_cel_file")]() mutable {
                              std::vector<ReferenceUpdate> changed;
                              for (auto& item : items) {
                                  try {
                                      auto type = utf8(item.path.extension());
                                      for (auto& ch : type)
                                          if (ch >= 'A' && ch <= 'Z')
                                              ch += 'a' - 'A';
                                      if (type != ".dga" && type != ".cel")
                                          throw std::invalid_argument(err0);
                                      auto bytes = read_file(item.path);
                                      if (item.snapshot.drawing && *item.snapshot.drawing == bytes)
                                          continue;
                                      auto data = decode_cel(bytes);
                                      if ((type == ".dga") != data.dga)
                                          throw std::invalid_argument(err1);
                                      if (item.snapshot.revision == UINT64_MAX)
                                          throw std::overflow_error("Reference revision overflow");
                                      ++item.snapshot.revision;
                                      item.snapshot.drawing = std::make_shared<const Bytes>(std::move(bytes));
                                  } catch (const std::exception& e) {
                                      item.error = e.what();
                                  }
                                  changed.push_back(std::move(item));
                              }
                              return changed;
                          });
    if (modal_references)
        rebuild = true;
}
void App::finish_references() {
    if (!checking.valid() || checking.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto results = checking.get();
        if (checking_serial != project_serial)
            return;
        for (auto& item : results) {
            if (!item.error.empty()) {
                message(tr("references.could_not_check_the_reference_kept_current_version") + tr(item.error));
                continue;
            }
            if (!item.id) {
                auto id = project.pin(std::move(item.snapshot), std::move(item.path));
                request(id, true);
                message(tr("references.external_reference_pinned") + project.drawing(id).name);
            } else if (project.notify_version(item.id, std::move(item.snapshot)))
                message(tr("references.new_version_available_kept_the_pinned_reference") +
                        project.drawing(item.id).name);
        }
        if (modal_references || !results.empty())
            rebuild = true;
    } catch (const std::exception& e) {
        message(tr(e.what()));
        rebuild = true;
    }
}
void App::update_pin(DrawingId id) {
    if (gesture || dragging || checking.valid())
        return;
    auto next = project.update_pin(id);
    capture_scrolls();
    scene().clear();
    if (subview == id)
        subview = next;
    if (reference_to_move == id)
        reference_to_move = next;
    for(auto& [_,position]:documents)if(position.drawing==id)position.drawing=next;
    for (auto& marked : selection)
        if (marked == id)
            marked = next;
    cache.erase(id);
    prepared.erase(id);
    requested.erase(id);
    request(next, true);
    refresh();
    message(tr("references.light_table_updated_to_v") + std::to_string(project.drawing(next).pinned->revision));
}
void App::reference_panel(ui::Rect v) {
    auto close = [this] {
        modal_references = false;
        rebuild = true;
    };
    const auto w = std::min(570.f, v.w - 24), h = std::min(482.f, v.h - 24);
    ui::Widget modal{Dlg, 0, ui::Kind::Modal, {(v.w - w) / 2, (v.h - h) / 2, w, h}, 22};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.on_event = [close](auto&, auto, const ui::Event& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(modal);
    const auto refs = project.references();
    label(580, Dlg, {22, 14, 160, 34}, tr("key_manager.light_table"), 19);
    button(
        581,
        Dlg,
        {w - 248, 15, 120, 33},
        tr("references.pin_file"),
        [this] { select_reference(); },
        false,
        !checking.valid());
    button(
        582,
        Dlg,
        {w - 119, 15, 98, 33},
        checking.valid() ? tr("references.checking") : tr("references.check_now"),
        [this] { check_references(); },
        false,
        !checking.valid());
    label(583, Dlg, {22, 58, w - 44, 22}, tr("references.pinned_files_are_checked_on_focus_only_update"), 12);
    auto rows = std::size_t(std::max(1.f, (h - 155) / 55));
    if (reference_start >= refs.size())
        reference_start = refs.empty() ? 0 : (refs.size() - 1) / rows * rows;
    if (refs.empty())
        label(584,
              Dlg,
              {20, 111, w - 40, 45},
              keys.hint("references.select_several_drawings_or_add_an_external_dga"),
              13,
              ui::Align::Center);
    for (std::size_t i = 0; i < rows && i + reference_start < refs.size(); ++i) {
        const auto ref = refs[reference_start + i];
        const auto& d = project.drawing(ref.id);
        const auto y = 90.f + 55 * i;
        const auto base = ModalStart + 5 * i;
        std::string info = (ref.tracked ? tr("references.following_keys")
                            : d.pinned  ? tr("references.pinned_v") + std::to_string(d.pinned->revision) + "  ·  "
                                        : tr("references.manual")) +
                           std::to_string(ref.opacity) + "%";
        ui::Widget preview{base, Dlg, ui::Kind::Canvas, {22, y, 62, 45}};
        preview.paint = [this, ref](auto& p, ui::Rect box) {
            if (auto it = cache.find(ref.id); it != cache.end() && it->second.thumb) {
                auto pic = it->second.thumb;
                auto s = std::min(box.w / pic->width, box.h / pic->height);
                p.image({box.x + (box.w - s * pic->width) / 2,
                         box.y + (box.h - s * pic->height) / 2,
                         s * pic->width,
                         s * pic->height},
                        pic);
            }
        };
        put(preview);
        label(base + 1,
              Dlg,
              {97, y, w - 303, 24},
              d.name + (d.pinned ? " · v" + std::to_string(d.pinned->revision) : std::string{}));
        if (ref.tracked)
            label(base + 2, Dlg, {97, y + 22, w - 303, 20}, info, 12);
        else {
            auto id = dynamic_id++;
            label(base + 2, Dlg, {97, y + 22, 48, 23}, std::to_string(ref.opacity) + "%", 12);
            slider(id,
                   Dlg,
                   {145, y + 22, std::max(1.f, w - 351), 23},
                   0,
                   100,
                   ref.opacity,
                   [this, key = ref.id, base](double n) {
                       auto percent = unsigned(std::round(n));
                       if (project.set_reference_opacity(key, percent)) {
                           scene().set_text(base + 2, std::to_string(percent) + "%");
                           scene().invalidate(Canvas);
                           composition.clear();
                           rebuild = true;
                       }
                   });
        }
        if (!d.available)
            button(
                base + 3,
                Dlg,
                {w - 196, y + 5, 94, 33},
                tr("align.move"),
                [this, ref, close] {
                    reference_to_move = ref.id;
                    close();
                    select_tool(Tool::LightMove);
                },
                reference_to_move == ref.id,
                project.editable() && ref.id != project.active_id());
        if (d.available)
            button(
                base + 3,
                Dlg,
                {w - 196, y + 5, 94, 33},
                tr("references.update_v") + std::to_string(d.available->revision),
                [this, id = d.id] { update_pin(id); },
                true,
                !checking.valid());
        button(base + 4, Dlg, {w - 94, y + 5, 73, 33}, tr("references.remove"), [this, id = d.id, scope=ref.scope] {
            project.unreference(id,scope);
            rebuild = true;
        });
    }
    if (refs.size() > rows) {
        button(
            585,
            Dlg,
            {22, h - 52, 74, 32},
            tr("dialogs.previous"),
            [this, rows] {
                reference_start -= std::min(rows, reference_start);
                rebuild = true;
            },
            false,
            reference_start != 0);
        button(
            586,
            Dlg,
            {103, h - 52, 74, 32},
            tr("dialogs.next"),
            [this, rows] {
                reference_start += rows;
                rebuild = true;
            },
            false,
            reference_start + rows < refs.size());
    }
    if (w > 426)
        button(
            588,
            Dlg,
            {194, h - 52, w - 316, 32},
            tr("align.start"),
            [this] { start_alignment(); },
            false,
            bool(alignment_pair()[1]));
    button(587, Dlg, {w - 108, h - 52, 86, 32}, tr("dialogs.done"), close, true);
}
} // namespace retas::studio
