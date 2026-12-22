#include "tool_shortcut.hpp"
#include "retas/profiles.hpp"
#include "retas/stylos_line_push.hpp"

#include <algorithm>
#include <iterator>
#include <vector>

namespace retas {
std::string_view next_tool_shortcut(const ShortcutProfile& profile, char16_t key, std::string_view current,
                                    const DocumentData* document) {
    std::vector<std::string_view> candidates;
    for (const auto& tool : factory_tools) {
        // TRNS, BFIL, FRMV and VPMV have no keyboard route in the desktop.
        if (!tool.key)
            continue;
        const auto binding = std::ranges::find(profile.tools, tool.tag, &ToolBinding::tag);
        if (binding != profile.tools.end() && binding->key == key)
            candidates.push_back(tool.mnemonic);
    }

    if (document && document->dga) {
        if (key == u'J') {
            const auto insert_after = [&](std::string_view anchor, std::string_view tool) {
                const auto it = std::ranges::find(candidates, anchor);
                candidates.insert(it == candidates.end() ? it : std::next(it), tool);
            };
            insert_after("JINT", "LSMT");
            if (can_stylos_line_push(*document))
                insert_after("LVOL", "LPUS");
            std::erase(candidates, "LCOL");
        }
        constexpr auto pen_tag = 0x50454e20u;
        const auto pen = std::ranges::find(profile.tools, pen_tag, &ToolBinding::tag);
        if (pen != profile.tools.end() ? pen->key == key : (candidates.empty() && key == u'X'))
            candidates.push_back("PEN ");
    }

    if (candidates.empty())
        return {};
    auto it = std::ranges::find(candidates, current);
    if (it == candidates.end() || ++it == candidates.end())
        return candidates.front();
    return *it;
}
}  // namespace retas
