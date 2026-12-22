#include "support.hpp"
#include "retas/studio/project.hpp"
#include <future>
#include <iostream>
using namespace retas;
using namespace retas::studio;

namespace {
Bytes drawing(int y) {
    auto p = Project::create(96, 72, 144, 1);
    if (y) {
        StylosPenSettings s;
        s.width_px = 3;
        s.sampling = false;
        const double v = y;
        const std::array<VectorBrushStrokeSample, 4> input{{{{7, v}, 1}, {{22, v}, 1}, {{40, v}, 1}, {{65, v}, 1}}};
        require(p.stroke(p.key(p.active_id()), s, 0xffff000000000000ull, input), "fixture stroke");
    }
    return encode_cel(p.active().document->data);
}
}  // namespace
int main() {
    try {
        auto working = Project::create(96, 72, 144, 1);
        ReviewBoard board("owner");
        board.add("owner", "A7", drawing(0));
        board.grant("owner", "A7", "A", Role::Artist);
        board.grant("owner", "A7", "B", Role::Artist);
        board.grant("owner", "A7", "check", Role::Reviewer);
        board.grant("owner", "A7", "watch", Role::Viewer);
        const auto initial = board.published("watch", "A7");
        const auto original = working.active_id();
        auto pin = working.pin(initial);
        const auto old = working.key(pin);
        require(working.references().size() == 1 && working.references().front().id == pin, "reference pinned");
        refused([&] { board.grant("A", "A7", "watch", Role::Artist); }, "artist changed someone else's grant");
        refused([&] { board.submit("watch", initial, drawing(10)); }, "read-only user submitted");
        const auto a = drawing(23), b = drawing(46);
        auto alice = std::async(std::launch::async, [&] { return board.submit("A", initial, a); });
        auto bob = std::async(std::launch::async, [&] { return board.submit("B", initial, b); });
        auto one = alice.get(), two = bob.get();
        require(one != two && board.pending("check", "A7").size() == 2 && board.pending("A", "A7").size() == 1 &&
                    board.pending("watch", "A7").empty(),
                "concurrent branches and review visibility");
        require(board.published("watch", "A7").revision == 1, "submitting must not publish");
        refused([&] { board.accept("A", one, initial); }, "artist published without permission");
        auto second = board.accept("check", one, initial);
        require(second.revision == 2 && *second.drawing == a, "accepted candidate not published");
        refused([&] { board.accept("check", two, initial, true); }, "stale review overwrote newer drawing");
        refused([&] { board.accept("check", two, second); }, "diverged branch published without review");
        require(working.notify_version(pin, second) && working.current(old),
                "notification replaced the pinned drawing");
        auto& held = working.drawing(pin);
        require(held.pinned->revision == 1 && held.available->revision == 2 && held.document->data.original &&
                    *held.document->data.original == *initial.drawing,
                "pending update changed pin bytes");
        working.activate(pin);
        require(!working.editable(), "pin editable");
        auto next = working.update_pin(pin);
        require(!working.current(old) && working.active_id() == next && !working.editable() &&
                    working.references()[0].id == next && *working.active().document->data.original == a,
                "opt in to a new reference version");
        require(!working.notify_version(next, initial), "late notification regressed a pin");
        auto third = board.accept("check", two, second, true);
        require(*third.drawing == b && third.revision == 3 && *second.drawing == a && *initial.drawing != a,
                "immutable reviewed versions");
        require(working.notify_version(next, third), "new published revision not announced");
        working.activate(original);
        require(working.editable() && !working.modified(), "pins changed the artist's document");
        const auto change = board.submit("A", third, drawing(12));
        board.return_to_artist("check", change);
        require(board.pending("check", "A7").empty() && board.published("A", "A7").revision == 3,
                "return affected the published drawing");
        board.revoke("owner", "A7", "A");
        refused([&] { board.published("A", "A7"); }, "revoked read");
        refused([&] { board.submit("A", initial, a); }, "revoked submission");
        Version bad = third;
        bad.drawing = initial.drawing;
        refused([&] { board.submit("B", bad, a); }, "foreign base accepted");
        std::cout << "Concurrent submissions, roles, explicit reviews and pinned drawing versions passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
