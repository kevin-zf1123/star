#include "session.hpp"
namespace retas::studio::sdk {
namespace {
void points(const Json& samples) {
    require(samples.is_array() && samples.size() <= 8192, "Invalid stroke samples");
    for (auto& sample : samples) {
        require(sample.is_array() && sample.size() == 3, "Invalid point");
        real(sample[0], -1000000, 1000000);
        real(sample[1], -1000000, 1000000);
        real(sample[2], 0, 1);
    }
}
}  // namespace
void Chain::cancel(Plugins* plugins) noexcept {
    if (!plugins || stages.empty())
        return;
    try {
        auto data = Json{{"phase", "cancel"},       {"interaction", interaction},   {"target", target},
                         {"points", Json::array()}, {"parameters", Json::object()}, {"modifiers", 0}}
                        .dump();
        for (auto& item : stages)
            (void)plugins->invoke(item, {data, {}}, grants);
    } catch (...) {
    }
}
star::Result Session::State::tools(View& v, const PluginCaller& caller, const Json& a) {
    fields(a, {"session", "target", "phase", "chain", "points", "axes", "modifiers", "parameters", "color", "width"});
    auto phase = identifier(a.at("phase"));
    const auto owner = caller.origin + ":" + std::to_string(caller.activation);
    auto prior = chains.find(owner);
    if (phase == "cancel") {
        if (prior != chains.end()) {
            auto node = chains.extract(prior);
            node.mapped().cancel(v.plugins);
        }
        return ok();
    }
    require(phase == "begin" || phase == "update" || phase == "end", "Invalid phase");
    auto& p = v.project;
    Chain gesture;
    struct Abort {
        Chain& chain;
        Plugins* manager;
        bool committed{};
        ~Abort() {
            if (!committed)
                chain.cancel(manager);
        }
    } abort{gesture, v.plugins};
    if (phase == "begin") {
        require(prior == chains.end(), "Interaction already active", STAR_BUSY);
        require(chains.size() < 32, "Too many interactions", STAR_LIMIT);
        gesture.chain = a.at("chain");
        gesture.grants = caller.grants;
        gesture.interaction = Production::new_id();
        gesture.target = a.at("target");
    } else {
        current(prior != chains.end());
        gesture = std::move(prior->second);
        chains.erase(prior);
        current(a.at("target") == gesture.target && a.at("chain") == gesture.chain);
    }
    writable(v);
    current(p.editable() && target(p, p.active_id()) == gesture.target);
    require(gesture.chain.is_array() && !gesture.chain.empty() && gesture.chain.size() <= 16, "Invalid tool chain");
    const auto& samples = a.at("points");
    points(samples);
    require(gesture.points.size() + samples.size() <= 8192, "Stroke too long", STAR_LIMIT);
    if (a.contains("axes")) {
        const auto& axes = a.at("axes");
        require(axes.is_array() && axes.size() == samples.size() && gesture.axes.size() == gesture.points.size(),
                "Misaligned pen axes");
        for (auto& axis : axes) {
            require(axis.is_array() && axis.size() == 4, "Expected tilt, rotation and time");
            real(axis.at(0), -360, 360);
            real(axis.at(1), -360, 360);
            real(axis.at(2), -3600, 3600);
            number(axis.at(3));
        }
        gesture.axes.insert(gesture.axes.end(), axes.begin(), axes.end());
    } else
        require(gesture.axes.empty() || samples.empty(), "Missing pen axes");
    gesture.points.insert(gesture.points.end(), samples.begin(), samples.end());
    gesture.grants &= caller.grants;
    auto input = Json{{"phase", phase},
                      {"interaction", gesture.interaction},
                      {"points", gesture.points},
                      {"axes", gesture.axes},
                      {"paper", {p.active().document->data.base.width(), p.active().document->data.base.height()}},
                      {"target", gesture.target},
                      {"modifiers", number(a.at("modifiers"), UINT32_MAX)},
                      {"parameters", a.at("parameters")},
                      {"color", number(a.at("color"))},
                      {"width", real(a.at("width"), 1, 100)}};
    require(input.at("parameters").is_object(), "Invalid tool parameters");
    size_t stage = 0;
    std::vector<uint8_t> data;
    Json output;
    int previous = -1;
    for (size_t i = 0; i < gesture.chain.size(); ++i) {
        const auto& ref = gesture.chain.at(i);
        fields(ref, {"plugin", "id", "version"});
        const bool last = i + 1 == gesture.chain.size();
        if (ref.at("plugin") == "star") {
            require(last && ref.at("id") == "pen" && number(ref.at("version")) == 1, "Invalid native terminal");
            output = {{"points", input.at("points")}, {"color", input.at("color")}, {"width", input.at("width")}};
            break;
        }
        auto item = lookup(v, caller, ref);
        require(item.grant == STAR_TOOLS, "Expected tool provider");
        auto order = item.kind == "input" ? 0 : item.kind == "processor" ? 1 : item.kind == "ruler" ? 2 : 3;
        require(order >= previous && (order == 1 || order != previous) && last == (order == 3), "Invalid stage order");
        previous = order;
        if (phase == "begin")
            gesture.stages.push_back(item);
        else
            current(stage < gesture.stages.size() && gesture.stages[stage].activation == item.activation);
        ++stage;
        auto reply = v.plugins->invoke(item, {input.dump(), {}}, gesture.grants);
        if (!reply)
            return reply;
        auto value = parse(reply.packet.json);
        if (last) {
            output = std::move(value);
            data = std::move(reply.packet.data);
        } else {
            fields(value, {"points"});
            points(value.at("points"));
            require(reply.packet.data.empty() &&
                        (gesture.axes.empty() || value.at("points").size() == gesture.axes.size()),
                    "Input processor changed sample alignment");
            input["points"] = std::move(value.at("points"));
        }
    }
    auto kind = gesture.stages.empty() ? std::string{} : gesture.stages.back().kind;
    std::string method;
    if (kind == "selection") {
        fields(output, {"selection"});
        const auto& selection = output.at("selection");
        auto op = identifier(selection.at("op"));
        require(op == "mask" || data.empty(), "Unexpected selection bytes");
        if (op == "rectangle") {
            fields(selection, {"op", "x", "y", "width", "height"});
            auto& base = p.active().document->data.base;
            auto x = number(selection.at("x"), base.width()), y = number(selection.at("y"), base.height());
            number(selection.at("width"), base.width() - x, 1);
            number(selection.at("height"), base.height() - y, 1);
        } else if (op == "mask") {
            fields(selection, {"op", "x", "y", "width", "height", "combine"});
            require(number(selection.at("width"), INT_MAX, 1) * number(selection.at("height"), INT_MAX, 1) ==
                        data.size(),
                    "Expected one mask byte per pixel");
        } else if (op == "ellipse" || op == "box") {
            fields(selection, {"op", "center", "radii", "angle", "combine"});
        } else if (op == "move") {
            fields(selection, {"op", "dx", "dy"});
        } else if (op == "expand" || op == "shrink") {
            fields(selection, {"op", "radius"});
        } else if (op == "color") {
            fields(selection, {"op", "mode", "rgba", "additive", "minimumWidth"});
        } else {
            fields(selection, {"op"});
            require(op == "all" || op == "clear" || op == "invert" || op == "fromLayer" || op == "addLayer" ||
                        op == "subtractLayer" || op == "toLayer",
                    "Unknown selection");
        }
        method = "document.selection";
    } else if (kind == "vector" && output.contains("vector")) {
        fields(output, {"vector"});
        require(data.empty(), "Unexpected path bytes");
        const auto& vector = output.at("vector");
        fields(vector, {"line", "dx", "dy", "width", "spans"});
        number(vector.at("line"), INT32_MAX);
        require(vector.size() > 1, "Missing vector edit");
        if (vector.contains("dx"))
            real(vector.at("dx"), -1000000, 1000000);
        if (vector.contains("dy"))
            real(vector.at("dy"), -1000000, 1000000);
        if (vector.contains("width"))
            real(vector.at("width"), .01, 1000);
        method = "document.vector";
    } else if (output.contains("points")) {
        require(data.empty(), "Unexpected stroke bytes");
        method = "document.stroke";
        fields(output, {"points", "color", "width"});
        points(output.at("points"));
        number(output.at("color"));
        real(output.at("width"), 1, 100);
    } else {
        require(kind != "vector", "Expected a path or stroke");
        fields(output, {"operations"});
        require(output.at("operations").is_array() && !output.at("operations").empty() &&
                    output.at("operations").size() <= 256,
                "Expected an edit");
        method = "document.edit";
    }
    if (phase != "end") {
        auto answer = result({{"preview", std::move(output)}}, std::move(data));
        chains.emplace(owner, std::move(gesture));
        abort.committed = true;
        return answer;
    }
    if (method == "document.selection" || method == "document.vector") {
        auto edit = output.at(kind);
        output = std::move(edit);
    }
    output["target"] = gesture.target;
    if (method != "document.stroke")
        output["label"] = gesture.stages.back().title;
    auto effective = caller;
    effective.grants = gesture.grants;
    auto answer = document(v, effective, method, output, data);
    abort.committed = bool(answer);
    return answer;
}
}  // namespace retas::studio::sdk
