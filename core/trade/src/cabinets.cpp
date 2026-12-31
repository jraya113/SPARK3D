// A cabinet from its outside sizes: two sides, a bottom, a top, a back and shelves. X goes to the right, Y to the back.
#include "answers.hpp"
#include "panels.hpp"

#include <algorithm>

namespace spark3d::trade {

namespace {

struct Sizes {
    double width, height, depth, board, back;
    int shelves;
    bool tabs;
    std::string material;
    [[nodiscard]] double Inside() const { return width - 2.0 * board; }
};

constexpr double kPlay = 0.2;     // Between a tab and its slot
constexpr double kSetBack = 20.0; // Of a shelf, for a door

double TabLength(const Sizes& s) { return std::min(s.depth / 5.0, 60.0); }
/// The middles of the two tabs along the depth of a board
std::array<double, 2> TabPlaces(const Sizes& s) { return {(s.depth - s.back) * 0.25, (s.depth - s.back) * 0.75}; }

/// The slots for the tabs of the bottom and the top go through the side.
Part Side(const Sizes& s) {
    Part side = Panel("Side", {s.board, s.depth, s.height}, Finish::Carcass);
    if (s.tabs) {
        side.name = "Side with slots " + Mm(s.height) + " x " + Mm(s.depth) + " x " + Mm(s.board);
        side.make = [s](PartMaker& maker) {
            const auto body = maker.Box("Side", {}, {s.board, s.depth, s.height});
            Outline slots;
            for (const double z : {0.5 * s.board, s.height - 0.5 * s.board}) {
                for (const double y : TabPlaces(s)) {
                    slots.Rectangle({y, z}, TabLength(s) + kPlay, s.board + kPlay);
                }
            }
            maker.Cut("Slots", body, {{}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}}, slots, s.board);
        };
    }
    return side;
}

/// The bottom and the top lie between the sides, in front of the back.
Part Board(const Sizes& s) {
    const double depth = s.depth - s.back;
    Part board = Panel("Board", {s.Inside(), depth, s.board}, Finish::Carcass);
    if (s.tabs) {
        board.name = "Board with tabs " + Mm(s.Inside()) + " x " + Mm(depth) + " x " + Mm(s.board);
        board.make = [s, depth](PartMaker& maker) {
            std::vector<kernel::Vec2> right{{s.Inside(), 0.0}};
            std::vector<kernel::Vec2> left{{0.0, depth}};
            const double half = 0.5 * TabLength(s);
            for (const double y : TabPlaces(s)) {
                right.insert(right.end(), {{s.Inside(), y - half}, {s.width - s.board, y - half}, {s.width - s.board, y + half}, {s.Inside(), y + half}});
            }
            for (const double y : {TabPlaces(s)[1], TabPlaces(s)[0]}) {
                left.insert(left.end(), {{0.0, y + half}, {-s.board, y + half}, {-s.board, y - half}, {0.0, y - half}});
            }
            std::vector<kernel::Vec2> corners{{0.0, 0.0}};
            corners.insert(corners.end(), right.begin(), right.end());
            corners.push_back({s.Inside(), depth});
            corners.insert(corners.end(), left.begin(), left.end());
            maker.Extrude("Board", LevelAt(0.0), Outline().Polygon(corners), s.board);
        };
    }
    return board;
}

} // namespace

Design Cabinet(const Answers& answers, const ICommandSession& /*session*/) {
    const Sizes s{answers.Number("width"),  answers.Number("height"),   answers.Number("depth"),   answers.Number("board"),
                  answers.Number("back"),   answers.Count("shelves"), answers.Yes("tabs"), answers.Text("material")};
    const double gap = (s.height - 2.0 * s.board - s.shelves * s.board) / (s.shelves + 1);
    if (s.Inside() < 20.0 || s.depth - s.back < kSetBack + 20.0 || gap < 20.0) {
        throw TradeError("The boards leave no room inside. Make the cabinet larger, or the boards thinner or fewer");
    }
    DesignMaker maker("Cabinet " + Mm(s.width) + " x " + Mm(s.height) + " x " + Mm(s.depth));
    const auto place = [&](Part part, const char* name, double x, double y, double z) {
        part.material = s.material;
        maker.Place(std::move(part), name, LevelAt(z, x, y));
    };
    place(Side(s), "Left side", 0.0, 0.0, 0.0);
    place(Side(s), "Right side", s.width - s.board, 0.0, 0.0);
    place(Board(s), "Bottom", s.board, 0.0, 0.0);
    place(Board(s), "Top", s.board, 0.0, s.height - s.board);
    place(Panel("Back", {s.Inside(), s.back, s.height}, Finish::Carcass), "Back", s.board, s.depth - s.back, 0.0);
    for (int i = 1; i <= s.shelves; ++i) {
        const std::string name = "Shelf " + std::to_string(i);
        place(Panel("Shelf", {s.Inside(), s.depth - s.back - kSetBack, s.board}, Finish::Carcass), name.c_str(), s.board, kSetBack,
              s.board + i * gap + (i - 1) * s.board);
    }
    return maker.Take("Each panel is a part of its own. Bill of Materials lists them, and Cut List says how to saw them.");
}

} // namespace spark3d::trade
