#include "app.hpp"
#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <iomanip>
#include <cmath>
#include <sstream>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
constexpr Id body = 39100, preview = 39101, commit = 39102;
std::string decimal(double n) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(12) << n;
    return stream.str();
}
double read_number(std::string_view value) {
    double n{};
    std::istringstream stream{std::string(value)};
    stream.imbue(std::locale::classic());
    return (stream >> n) && stream.eof() && std::isfinite(n) ? n : NAN;
}
}  // namespace
struct AnimationPage {
    AnimationPaper draft;
    bool enabled{true};
    std::array<std::string, 14> values;
    void fill() {
        auto& p = draft;
        values = {decimal(p.width),          decimal(p.height),   decimal(p.drawing_width),
                  decimal(p.drawing_height), decimal(p.offset_x), decimal(p.offset_y)};
        for (unsigned i = 0; i < 4; ++i) {
            values[6 + i] = decimal(p.margins[i]);
            values[10 + i] = decimal(p.safe[i]);
        }
    }
    std::optional<AnimationPaper> read() const {
        auto p = draft;
        auto n = [&](int i) { return read_number(values[i]); };
        p.width = n(0);
        p.height = n(1);
        p.drawing_width = p.drawing ? n(2) : p.width;
        p.drawing_height = p.drawing ? n(3) : p.height;
        p.offset_x = p.drawing ? n(4) : 0;
        p.offset_y = p.drawing ? n(5) : 0;
        for (unsigned i = 0; i < 4; ++i) {
            p.margins[i] = n(6 + i);
            if (p.action)
                p.safe[i] = n(10 + i);
        }
        if (!p.valid() || p.paper_width() > 20000 || p.paper_height() > 20000 || p.paper_width() < 1 ||
            p.paper_height() < 1 || std::floor(p.width) != p.width || std::floor(p.height) != p.height)
            return {};
        return p;
    }
};
void App::animation_paper_dialog(ui::Rect viewport) {
    const bool creating = cut.creating_frames;
    if (!creating && !project.editable()) {
        cut.page = CutPage::None;
        return;
    }
    if (!cut.frame_edit) {
        auto& model = *(cut.frame_edit = std::make_shared<AnimationPage>());
        auto& p = model.draft;
        if (cut.frames_on_paper)
            p = *cut.frames_on_paper;
        if (creating) {
            auto w = read_number(cut.fields[3]), h = read_number(cut.fields[4]);
            if (w > 0)
                p.width = w;
            if (h > 0)
                p.height = h;
        } else if (!cut.frames_on_paper) {
            const auto& base = project.active().document->data.base;
            p.width = base.width();
            p.height = base.height();
        }
        if (!cut.frames_on_paper) {
            p.drawing_width = p.width;
            p.drawing_height = p.height;
            p.drawing = false;
            p.safe = {std::round(p.width * .05), std::round(p.height * .05), std::round(p.width * .05),
                      std::round(p.height * .05)};
        }
        model.fill();
    }
    auto model = cut.frame_edit;
    auto close = [this, creating] {
        cut.page = creating ? CutPage::Create : CutPage::None;
        cut.creating_frames = false;
        cut.frame_edit.reset();
        cut.error.clear();
        rebuild = true;
    };
    const auto w = std::min(656.f, viewport.w - 18), h = std::min(613.f, viewport.h - 18);
    const Box box{viewport.x + (viewport.w - w) / 2, viewport.y + (viewport.h - h) / 2, w, h};
    Widget shell{Dlg, 0, Kind::Modal, box, 50};
    shell.translucent = preferences_.placement != GlassPlacement::Off;
    shell.radius = 18;
    shell.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(std::move(shell));
    label(39103, Dlg, {16, 10, w - 60, 32}, tr("animationPaper.title"), 18);
    icon(39104, Dlg, {w - 42, 10, 31, 31}, Glyph::Close, tr("dialogs.cancel"), close);
    put({body, Dlg, Kind::Group, {12, 49, w - 18, h - 108}});
    const auto inner = w - 36;
    const auto short_side = inner < 460;
    const auto col = (inner - 8) * .5f;
    const auto block = short_side ? inner : col;
    auto field = [&](unsigned index, const char* key, float x, float y, float width, bool enabled = true) {
        auto left = std::min(86.f, width * .42f);
        label(39140 + index, body, {x, y, left - 2, 32}, tr(key), 12);
        Widget input{39120 + index, body, Kind::TextField, {x + left, y, width - left, 32}, 0, model->values[index]};
        input.accessible_name = tr(key);
        input.enabled = model->enabled && enabled;
        input.on_event = [this, index, model](auto& s, auto id, const auto& event) {
            if (event.type == ui::Input::Change) {
                model->values[index] = s.get(id).text;
                if (s.contains(preview))
                    s.invalidate(preview);
                if (s.contains(39105))
                    s.set_text(39105, {});
            }
            if (event.type == ui::Input::KeyDown && event.key == ui::Key::Return)
                s.focus(0);
        };
        put(std::move(input));
    };
    auto& f = model->draft;
    auto toggle = [&](Id id, float x, float y, float width, const char* key, bool& v, bool enabled = true) {
        glass_toggle(
            id, body, {x, y, width, 32}, tr(key), v,
            [this, model, ptr = &v] {
                *ptr = !*ptr;
                if (ptr == &model->draft.action && *ptr)
                    model->draft.show_action = true;
                rebuild = true;
            },
            enabled, {}, 0, id == 39110 ? std::optional{Glyph::Eye} : std::nullopt);
    };
    toggle(39106, 0, 0, block, "animationPaper.enabled", model->enabled);
    field(0, "animationPaper.width", 0, 41, block);
    field(1, "animationPaper.height", 0, 81, block);
    toggle(39107, 0, 121, block, "animationPaper.drawing", f.drawing, model->enabled);
    field(2, "animationPaper.width", 0, 161, (block - 6) * .5f, f.drawing);
    field(3, "animationPaper.height", (block + 6) * .5f, 161, (block - 6) * .5f, f.drawing);
    const auto basis_y = 206.f;
    for (int i = 0; i < 9; ++i)
        button(
            39160 + i, body, {3.f + (i % 3) * 28, basis_y + (i / 3) * 28, 25, 25},
            static_cast<int>(f.anchor) == i ? "●" : "·",
            [this, model, i] {
                model->draft.anchor = unsigned(i);
                rebuild = true;
            },
            static_cast<int>(f.anchor) == i, model->enabled && f.drawing, tr("animationPaper.anchor"));
    field(4, "animationPaper.x", 95, basis_y + 2, block - 95, f.drawing);
    field(5, "animationPaper.y", 95, basis_y + 42, block - 95, f.drawing);
    const float p_top = short_side ? 306 : 0;
    const float p_height = short_side ? 204 : 288;
    Widget pic{preview, body, Kind::Canvas, {short_side ? 0 : col + 8, p_top, block, p_height}};
    pic.paint = [this, model](auto& p, Box r) {
        auto c = ui::palette(scene().theme());
        p.control(r, c.background, 12);
        auto paper = model->read();
        if (!paper || !model->enabled) {
            p.text(r, tr(model->enabled ? "animationPaper.invalid" : "dialogs.off"), c.secondary, 12,
                   ui::Align::Center);
            return;
        }
        const auto pw = paper->paper_width(), ph = paper->paper_height();
        auto stage = r.inset(16);
        stage.h -= 30;
        auto page = fit(stage, static_cast<float>(pw), static_cast<float>(ph));
        p.box(page, ui::Color::rgb(0xffffff));
        auto frame = [&](AnimationPaper::Box b, unsigned color) {
            const auto scale = page.w / pw;
            Box rect{page.x + static_cast<float>(b.x * scale), page.y + static_cast<float>(b.y * scale),
                     static_cast<float>(b.width * scale), static_cast<float>(b.height * scale)};
            p.clipped(page).box(rect, {0, 0, 0, 0}, 0, ui::Color::rgb(color), 1.3f);
        };
        if (paper->drawing)
            frame(paper->drawing_box(), 0xa046ab);
        frame(paper->base_box(), 0x1765db);
        if (paper->action)
            frame(paper->action_box(), 0x088866);
        p.text({r.x, r.y + r.h - 34, r.w, 26}, decimal(pw) + " × " + decimal(ph) + " px", c.ink, 14, ui::Align::Center);
    };
    put(std::move(pic));
    const float y = p_top + p_height + 9;
    auto margins = [&](unsigned start, float top, bool enabled) {
        constexpr const char* names[]{"animationPaper.left", "animationPaper.top", "animationPaper.right",
                                      "animationPaper.bottom"};
        for (unsigned i = 0; i < 4; ++i) {
            const auto width = short_side ? col : (inner - 21) / 4;
            field(start + i, names[i], (i % (short_side ? 2 : 4)) * (width + 7), top + (i / (short_side ? 2 : 4)) * 38,
                  width, enabled);
        }
    };
    label(39109, body, {0, y, inner, 26}, tr("animationPaper.margins"), 14);
    margins(6, y + 29, true);
    float by = y + (short_side ? 110 : 70);
    toggle(39108, 0, by, col, "animationPaper.action", f.action, model->enabled);
    toggle(39110, col + 8, by, col, "animationPaper.show", f.show, model->enabled);
    margins(10, by + 39, f.action);
    const float end = by + (short_side ? 120 : 80);
    label(39111, body, {0, end, inner, 32}, tr("animationPaper.hint"), 12);
    scene().set_vertical_scroll(body, end + 39, 0);
    label(39105, Dlg, {16, h - 50, w - 251, 36}, cut.error, 11);
    button(39112, Dlg, {w - 225, h - 49, 95, 34}, tr("dialogs.cancel"), close);
    button(
        commit, Dlg, {w - 123, h - 49, 106, 34}, tr("media.apply"),
        [this, model, close, creating] {
            auto next = model->enabled ? model->read() : std::optional<AnimationPaper>{};
            if (model->enabled && !next) {
                cut.error = tr("animationPaper.invalid");
                scene().set_text(39105, cut.error);
                return;
            }
            if (creating) {
                cut.frames_on_paper = next;
                if (next) {
                    cut.fields[3] = std::to_string(std::lround(next->width));
                    cut.fields[4] = std::to_string(std::lround(next->height));
                }
                close();
                return;
            }
            auto old = project.animation_paper();
            close();
            if (next == old)
                return;
            begin_canvas_size(true);
            if (!canvas_size)
                return;
            auto& state = *canvas_size;
            state.replace_frames = true;
            state.frames = next;
            if (next) {
                state.place(static_cast<int>(std::lround(next->paper_width())),
                            static_cast<int>(std::lround(next->paper_height())));
                if (old) {
                    state.bounds.x = static_cast<int>(std::lround(old->margins[0] - next->margins[0]));
                    state.bounds.y = static_cast<int>(std::lround(old->margins[1] - next->margins[1]));
                }
            }
            apply_canvas_size();
        },
        true);
}
}  // namespace retas::studio
