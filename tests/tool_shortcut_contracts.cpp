#include "../src/workflow/tool_shortcut.hpp"
#include "retas/document.hpp"
#include "retas/profiles.hpp"
#include "retas/stylos_vector_layer.hpp"

#include <algorithm>
#include <stdexcept>

int main() {
    using namespace retas;
    auto profile = default_shortcuts();
    auto data = make_document(128, 128, 32, 144);
    const auto expect = [&](char16_t key, std::string_view current, std::string_view next) {
        if (next_tool_shortcut(profile, key, current, &data) != next)
            throw std::runtime_error("Unexpected tool after " + std::string(current));
    };
    expect(u'J', "JINT", "LVOL");
    expect(u'J', "LVOL", "LCOL");
    expect(u'J', "LCOL", "JINT");
    expect(u'P', "", "PNCL");
    expect(u'F', "", "BKT ");
    expect(u'X', "", "");
    expect(u'Y', "SLTR", "SLOB");
    expect(u'Y', "SLOB", "SLTR");

    data.dga = true;
    expect(u'J', "JINT", "LSMT");
    expect(u'J', "LSMT", "LVOL");
    expect(u'J', "LVOL", "JINT");
    expect(u'X', "", "PEN ");
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    expect(u'J', "LVOL", "LPUS");
    expect(u'J', "LPUS", "JINT");
    data.layers.front().common.flags[1] = 0;
    expect(u'J', "LVOL", "JINT");

    // An imported binding owns X. An explicit pen binding joins its new group.
    std::ranges::find(profile.tools, 0x504e434cu, &ToolBinding::tag)->key = 'X';
    expect(u'X', "PNCL", "PNCL");
    profile.tools.push_back({0x50454e20u, 'B'});
    expect(u'B', "BRSH", "PEN ");
    expect(u'B', "PEN ", "BRSH");
    data.dga = false;
    expect(u'B', "BRSH", "BRSH");
    profile.tools.push_back({0x54524e53u, 'Q'});
    expect(u'Q', "", "");
}
