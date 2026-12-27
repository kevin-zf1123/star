#include "app.hpp"
#include "tool_palette.hpp"
#include <algorithm>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Widget;
using ui::Kind;
using ui::Rect;

struct Template {
    std::string name;
    std::size_t slot{};
    const ToolRecipe* output{};
};
struct ToolSection {
    std::string title;
    std::vector<Template> items;
};
struct ToolList {
    std::vector<ToolSection> groups;
    std::size_t group{}, index{};
    const Template& choice() const { return groups.at(group).items.at(index); }

    void add(const std::string& section, Template item, bool select) {
        auto at = std::ranges::find(groups, section, &ToolSection::title);
        if (at == groups.end()) {
            groups.push_back({section});
            at = std::prev(groups.end());
        }
        if (select) {
            group = std::size_t(at - groups.begin());
            index = at->items.size();
        }
        at->items.push_back(std::move(item));
    }
};
}  // namespace

struct App::ShelfCreation {
    Id panel{};
    ShelfBox destination;
    std::deque<Subtool> defaults;
    ToolList processing, bundled;
    Form form{};
    bool factory{}, renamed{};
    std::string name, error;

    ToolList& list() { return factory ? bundled : processing; }
    void refresh(const InputProfile& keys, bool preserve_input = false) {
        error.clear();
        const auto& selected = list().choice();
        const auto& initial = defaults.at(selected.slot);
        if (factory)
            form = initial.options.process.input;
        else if (!preserve_input || !accepts_input(*selected.output, form))
            form = selected.output->input;
        if (renamed)
            return;
        const auto& base = selected.name;
        name = base;
        for (unsigned n = 2; std::ranges::any_of(keys.subtools,
                                                 [&](const auto& entry) {
                                                     return entry.shelf() == destination.owner &&
                                                            entry.shelf_group == destination.name &&
                                                            display_title(entry.title) == name;
                                                 });
             ++n)
            name = base + " " + std::to_string(n);
    }
};

void App::create_shelf_item(Id view, const OrbTool& current, ShelfBox destination, bool factory) {
    if (input_error || gesture || helper_drag || dialog)
        return;
    // Materialize a fresh catalogue only when opening this dialog. A renamed,
    // relocated, edited or removed personal tool cannot alter a factory copy.
    StrokeOptions base;
    auto stock = InputProfile::read({}, base);
    for (const auto& tip : brush_book.factory)
        stock.add_brush(tip, base);
    for (unsigned value = 0; value <= unsigned(Tool::Last); ++value)
        if (!stock.slot(stock.current(Tool(value))) && native_output(Tool(value)))
            stock.ensure_slot(Tool(value), base);
    auto draft = std::make_shared<ShelfCreation>();
    draft->panel = view;
    draft->destination = std::move(destination);
    const auto* active = keys.slot(current.slot);
    const auto* selected = active ? active->output() : native_output(current.tool);
    auto& catalogue = draft->defaults;
    const bool has_default = stock.slot(current.slot) != nullptr;
    catalogue = std::move(stock.subtools);
    for (auto* group : orb_groups({}))
        for (auto owner : group->tools)
            for (std::size_t i = 0; i < catalogue.size(); ++i) {
                auto& source = catalogue[i];
                if (source.tool != owner || !source.output() || !source.selectable())
                    continue;
                const bool requested = owner == current.tool && (source.id == current.slot ||
                                                                 (!has_default && source.id == stock.current(owner)));
                draft->bundled.add(group->label(), {display_title(source.title), i, source.output()}, requested);
            }
    bool matched = false;
    for (const auto& method : creation_outputs(selected)) {
        const auto* r = method.recipe;
        auto at = std::ranges::find_if(catalogue, [&](const auto& s) {
            return s.output() == r && s.selectable() && (r->tool != Tool::Ink || s.tool == Tool::Ink);
        });
        if (at == catalogue.end()) {
            if (r->tool == Tool::Ink)
                continue;
            StrokeOptions initial;
            initial.process = ProcessSettings::from(*r);
            catalogue.push_back(
                {std::string(r->id), std::string(r->title), r->tool, std::move(initial), std::string(r->id)});
            at = std::prev(catalogue.end());
        }
        const bool select = r == selected || (!matched && !selected && r->tool == current.tool);
        draft->processing.add(method.group, {method.label, std::size_t(at - catalogue.begin()), r}, select);
        matched |= select;
    }
    if (draft->bundled.groups.empty() || draft->processing.groups.empty())
        return;
    draft->factory = factory;
    draft->form = active ? active->options.process.input : draft->list().choice().output->input;
    draft->refresh(keys, true);
    shelf_creation = std::move(draft);
    rebuild = true;
}

void App::confirm_shelf_creation() {
    if (!shelf_creation || input_error || gesture || helper_drag)
        return;
    auto& draft = *shelf_creation;
    auto fail = [&](const char* key) {
        draft.error = tr(key);
        rebuild = true;
    };
    auto first = draft.name.find_first_not_of(" \t\r\n");
    if (first == draft.name.npos)
        return fail("shelf.name");
    const auto& item = draft.list().choice();
    auto slot = draft.defaults.at(item.slot);
    if (slot.owns_tip() && (!slot.options.ink_style || !brush_book.ready || brush_book.protected_file))
        return fail("brush.invalid");
    if (!draft.factory) {
        const auto* output = item.output;
        if (output->output == Output::NativeTool)
            output = native_alternate(output->tool, draft.form);
        if (!output || !accepts_input(*output, draft.form))
            return fail("shelf.invalidPair");
        slot.configure(*output, draft.form);
    }
    slot.title = draft.name.substr(first, draft.name.find_last_not_of(" \t\r\n") + 1 - first);
    slot.toolbox = draft.destination.owner;
    slot.shelf_group = draft.destination.name;
    if (slot.owns_tip())
        slot.options.ink_title = slot.title;
    const auto tool = slot.tool;
    keys.store_tools(options);
    auto id = keys.append_copy(std::move(slot));
    auto* added = keys.edit_slot(id);
    added->register_defaults();
    if (added->owns_tip()) {
        write_brush_override(added->as_preset());
        brush_book.save();
    }
    if (auto panel = panels.layout.panels.find(draft.panel); panel != panels.layout.panels.end()) {
        panel->second.shelf_item = "preset/" + id;
        panel->second.shown_box = toolbox_id(draft.destination.owner, draft.destination.name);
        panel->second.shelf_seen.clear();
    }
    shelf_creation.reset();
    choose_tool(tool, id);
    queue_input_settings();
    panels.changed = rebuild = true;
}

void App::shelf_creation_modal(Rect area) {
    const auto draft = shelf_creation;
    const float width = std::min(476.f, area.w - 16);
    const float height = std::min(362.f, area.h - 16);
    const float margin = width < 330 ? 10 : 18;
    const float half = (width - 2 * margin - 6) / 2;
    const auto close = [this] {
        shelf_creation.reset();
        rebuild = true;
    };
    Widget panel{
        Dlg, 0, Kind::Modal, {area.x + (area.w - width) / 2, area.y + (area.h - height) / 2, width, height}, 80};
    panel.radius = ui::design::radius.dialog;
    settings_modal(std::move(panel), 39200, close);
    const auto& box = draft->destination;
    const auto title = toolbox_title(toolbox_id(box.owner, box.name));
    label(39201, Dlg, {margin, 8, width - margin - 52, 30}, tr("shelf.box") + "  ·  " + title, 16);
    auto choose = [this, draft](bool factory) {
        if (std::exchange(draft->factory, factory) == factory)
            return;
        draft->refresh(keys);
        rebuild = true;
    };
    button(39202, Dlg, {margin, 45, half, 33}, tr("shelf.new"), [choose] { choose(false); }, !draft->factory);
    button(
        39203, Dlg, {margin + half + 6, 45, half, 33}, tr("shelf.factory"), [choose] { choose(true); }, draft->factory);
    const float left = std::min(width * .34f, 135.f);
    const float pitch = std::min(44.f, std::max(33.f, (height - 146) / 4.f));
    const float start = 88;
    auto field = [&](int line, const char* caption) {
        auto y = start + line * pitch;
        const float h = std::min(33.f, pitch - 3);
        label(dynamic_id++, Dlg, {margin, y, left - margin - 4, h}, tr(caption), 13);
        return Rect{left, y, width - left - margin, h};
    };
    Widget input{39204, Dlg, Kind::TextField, field(0, "shelf.toolName"), 0, draft->name};
    input.accessible_name = input.tip = tr("shelf.toolName");
    input.on_event = [this, draft, close](auto& s, Id id, const ui::Event& e) {
        if (e.type == ui::Input::Change) {
            draft->name = s.get(id).text;
            draft->renamed = true;
        } else if (e.type == ui::Input::Action)
            confirm_shelf_creation();
        else if (e.type == ui::Input::KeyDown && e.key == ui::Key::Escape)
            close();
    };
    put(std::move(input));
    auto& list = draft->list();
    std::vector<std::string> groups, items;
    for (const auto& group : list.groups)
        groups.push_back(group.title);
    for (const auto& item : list.groups.at(list.group).items)
        items.push_back(item.name);
    dropdown(39205, Dlg, field(1, draft->factory ? "shelf.factoryGroup" : "studioTools.output"), std::move(groups),
             list.group, [this, draft](auto n) {
                 auto& choices = draft->list();
                 if (n >= choices.groups.size())
                     return;
                 choices.group = n;
                 choices.index = 0;
                 draft->refresh(keys, true);
                 rebuild = true;
             });
    dropdown(39206, Dlg, field(2, draft->factory ? "shelf.factoryItem" : "shelf.variant"), std::move(items), list.index,
             [this, draft](auto n) {
                 auto& choices = draft->list();
                 if (n >= choices.groups.at(choices.group).items.size())
                     return;
                 choices.index = n;
                 draft->refresh(keys, true);
                 rebuild = true;
             });
    auto* output = list.choice().output;
    auto inputs = compatible_inputs(*output);
    auto picker = field(3, "studioTools.source");
    if (draft->factory)
        label(39207, Dlg, picker, form_title(*output, draft->form), 13);
    else {
        std::vector<std::string> forms;
        for (auto form : inputs)
            forms.push_back(form_title(*output, form));
        auto selected = std::ranges::find(inputs, draft->form);
        dropdown(39207, Dlg, picker, std::move(forms), std::size_t(selected - inputs.begin()), [draft, inputs](auto n) {
            if (n < inputs.size())
                draft->form = inputs[n];
        });
    }
    if (height > start + 4 * pitch + 67 || !draft->error.empty())
        label(39208, Dlg, {margin, height - 82, width - 2 * margin, 25},
              draft->error.empty()
                  ? (draft->factory ? tr("shelf.factoryHint") : tr("shelf.destination") + "  ·  " + title)
                  : draft->error,
              12);
    const float w = std::min(110.f, half);
    button(39209, Dlg, {width - margin - 2 * w - 7, height - 48, w, 34}, tr("dialogs.cancel"), close);
    button(
        39210, Dlg, {width - margin - w, height - 48, w, 34}, tr("shelf.addTool"), [this] { confirm_shelf_creation(); },
        true);
}
}  // namespace retas::studio
