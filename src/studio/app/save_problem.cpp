#include "app.hpp"
#include <algorithm>
#include <chrono>

namespace retas::studio {
namespace {
DrawingId drawing_at(const Project& project, const fs::path& path) {
    for (const auto& d : project.drawings())
        if (!d.reference_only && d.document && !path.empty() && d.document->path == path)
            return d.id;
    return {};
}
}  // namespace

bool App::replaceable_target() const {
    if (save_target.empty())
        return false;
    if (project.clip_file() || project.spider_file() || project.packed())
        return project.source_path() == save_target;
    return drawing_at(project, save_target) || (project.sheet() && project.sheet_path() == save_target);
}
void App::save_separately() {
    close_popup_panel();
    save_warning = SaveWarning::Closed;
    rebuild = true;
    if (project.spider_file())
        cut_page(CutPage::SpiderSave);
    else if (project.clip_file())
        cut_page(CutPage::ClipSave);
    else if (project.sheet())
        cut_page(CutPage::Save);
    else
        save(true);
}
void App::confirm_replace() {
    if (save_warning != SaveWarning::Confirm || busy() || !replaceable_target() || opening.valid() || dialog ||
        gesture || helper_drag || dragging)
        return;
    save_warning = SaveWarning::Closed;
    rebuild = true;
    try {
        if (project.packed() || project.clip_file() || project.spider_file()) {
            project.remember_timeline(bank, track, frame);
            cut.job = project.replace_container(bank, preferences_.saved_minimum_width, stored_profile());
            cut.clip_job = project.clip_file();
            cut.spider_job = project.spider_file();
            cut.saving_original = cut.work_save = true;
        } else if (auto id = drawing_at(project, save_target)) {
            auto job = project.save_async(id, save_target, preferences_.saved_minimum_width, true);
            saving.emplace(id, Saving{std::move(job), save_target});
        } else {
            autosave.manual_sheet = true;
            autosave.score = project.save_sheet_async(save_target, true);
        }
        message(tr("cut.writing"));
    } catch (const std::exception& e) {
        fail_saves(e, save_target);
    }
}

void App::save_problem(ui::Rect v) {
    using ui::Kind;
    const auto confirm = save_warning == SaveWarning::Confirm;
    const float w = std::min(546.f, v.w - 20), h = std::min(confirm ? 247.f : 395.f, v.h - 20);
    ui::Widget pane{Dlg, 0, Kind::Modal, {(v.w - w) / 2, (v.h - h) / 2, w, h}, 35};
    pane.radius = 16;
    auto dismiss = [this] {
        save_warning = SaveWarning::Closed;
        rebuild = true;
    };
    settings_modal(std::move(pane), SaveWarningClose, dismiss);
    label(dynamic_id++, Dlg, {17, 9, w - 70, 32}, tr(confirm ? "save.confirmTitle" : "save.cannotReplace"), 17);
    const float width = w - 38;
    const ui::Id body = dynamic_id++;
    put({body, Dlg, Kind::Group, {15, 48, w - 21, h - 61}});
    float y = 0;
    auto wrap = [&](const std::string& line, unsigned max) {
        auto start = std::size_t{};
        const auto limit = std::max(10, int(width / 13));
        for (unsigned i = 0; i < max && start < line.size(); ++i) {
            auto end = start;
            for (int count = 0; count < limit && end < line.size(); ++count) {
                ++end;
                while (end < line.size() && (static_cast<unsigned char>(line[end]) & 0xc0) == 0x80)
                    ++end;
            }
            label(dynamic_id++, body, {1, y, width, 20}, line.substr(start, end - start), 12);
            y += 20;
            start = end;
        }
    };
    const auto ready = !busy() && !opening.valid() && !dialog;
    ui::Widget path{dynamic_id++, body, Kind::Label, {0, y, width, 25}, 0, utf8(save_target.filename())};
    path.tip = utf8(save_target);
    put(std::move(path));
    y += 30;
    if (confirm) {
        wrap(tr(project.clip_file() ? "save.confirmClip" : "save.confirmFile"), 6);
        y += 11;
        button(
            SaveBack, body, {0, y, (width - 7) * .46f, 35}, tr("dialogs.cancel"),
            [this] {
                save_warning = SaveWarning::Options;
                rebuild = true;
            },
            true);
        button(
            SaveConfirmed, body, {(width - 7) * .46f + 7, y, (width - 7) * .54f, 35}, tr("save.replace"),
            [this] { confirm_replace(); }, false, ready && replaceable_target());
        y += 38;
    } else {
        wrap(save_error, 5);
        wrap(recovery_notice(), 2);
        y += 10;
        auto row = [&](ui::Id id, const char* title, std::function<void()> fn, bool enabled = true) {
            button(id, body, {0, y, width, 33}, tr(title), std::move(fn), id == SaveElsewhere, ready && enabled);
            y += 38;
        };
        row(SaveRetry, "save.retry", [this, dismiss] {
            dismiss();
            try {
                if (auto id = drawing_at(project, save_target);
                    id && !project.packed() && !project.clip_file() && !project.spider_file())
                    queue_save(id, save_target);
                else
                    save_all();
            } catch (const std::exception& e) {
                fail_saves(e, save_target);
            }
        });
#ifdef RETAS_IOS_PROVIDER
        row(
            SaveAuthorize, "save.grantFolder",
            [this] {
                dialog = true;
                auto expected = save_target;
                auto serial = project_serial;
                window->open_folder([this, expected, serial](std::string folder) {
                    dialog = false;
                    rebuild = true;
                    if (folder.empty() || project_serial != serial || save_target != expected)
                        return;
                    std::error_code ec;
                    if (!fs::equivalent(path_of(folder), expected.parent_path(), ec)) {
                        message(tr("save.wrongFolder"));
                        return;
                    }
                    save_warning = SaveWarning::Closed;
                    try {
                        save_all();
                    } catch (const std::exception& e) {
                        fail_saves(e, expected);
                    }
                });
            },
            replaceable_target());
#endif
        row(
            SaveBackup, "save.backupHere",
            [this, dismiss] {
                dismiss();
                if (project.clip_file() || project.spider_file()) {
                    try {
                        auto dir = fs::absolute(opts.settings).parent_path() / "Backups";
                        fs::create_directories(dir);
                        auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::system_clock::now().time_since_epoch())
                                         .count();
                        auto name = project.source_path().stem();
                        name += path_of("-" + std::to_string(stamp) + (project.spider_file() ? ".spider" : ".clip"));
                        if (project.spider_file())
                            save_spider(dir / name);
                        else
                            save_clip(dir / name, true);
                        cut.local_backup = cut.job.valid();
                        return;
                    } catch (const std::exception&) {
                        // Even when an imported resource cannot be rewritten to
                        // CLIP the session archive can retain the editable data.
                    }
                }
                recovery = Recovery::Pending;
                checkpoint(true);
            },
            !session_path().empty());
        row(SaveElsewhere, "save.newFile", [this] { save_separately(); });
        row(
            SaveForce, "save.force",
            [this] {
                save_warning = SaveWarning::Confirm;
                rebuild = true;
            },
            replaceable_target());
    }
    scene().set_vertical_scroll(body, y + 3, 0, 32);
}
}  // namespace retas::studio
