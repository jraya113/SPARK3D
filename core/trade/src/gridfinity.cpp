// Bins and baseplates of Gridfinity, the open storage grid by Zack Freedman (MIT): squares of 42 mm and steps of 7 mm.
#include "answers.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::trade {

using kernel::Plane3;
using kernel::Vec2;

namespace {

constexpr double kPitch = 42.0;
constexpr double kStep = 7.0;
constexpr double kPlay = 0.5;       // A bin is smaller than its squares by this
constexpr double kCorner = 3.75;    // Radius of a bin
constexpr double kFootLow = 0.8;    // The foot, from the floor up: slanted, straight, slanted
constexpr double kFootMiddle = 1.8;
constexpr double kFootTop = 2.15;
constexpr double kFoot = kFootLow + kFootMiddle + kFootTop;
constexpr double kWall = 1.2;
constexpr double kFloor = 1.2;      // Above the feet
constexpr double kLipLow = 0.7;     // The lip that holds the bin above
constexpr double kLipMiddle = 1.8;
constexpr double kLipTop = 1.3;     // The full 1.9 would end in a sharp edge.
constexpr double kLipDeep = 1.9 + kLipLow; // How far the lip stands in at its lowest place
constexpr double kMagnetPlace = 13.0; // From the middle of a square
constexpr double kMagnetWide = 6.5;
constexpr double kMagnetDeep = 2.4;
constexpr double kSlant = 45.0;
constexpr int kMostSquares = 144;

/// Seen from below, for shapes that go down
Plane3 Below(double z) {
    return {{0.0, 0.0, z}, {0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}};
}

/// The same square on all places. The corner of the first one is the origin. Seen from below, y runs the other way.
Outline Squares(int nx, int ny, double size, double radius, bool fromBelow) {
    Outline out;
    for (int x = 0; x < nx; ++x) {
        for (int y = 0; y < ny; ++y) {
            const double v = (y + 0.5) * kPitch;
            out.Rectangle({(x + 0.5) * kPitch, fromBelow ? -v : v}, size, size, radius);
        }
    }
    return out;
}

Outline Magnets(int nx, int ny) {
    Outline out;
    for (int x = 0; x < nx; ++x) {
        for (int y = 0; y < ny; ++y) {
            for (const double u : {-kMagnetPlace, kMagnetPlace}) {
                for (const double v : {-kMagnetPlace, kMagnetPlace}) {
                    out.Circle({(x + 0.5) * kPitch + u, (y + 0.5) * kPitch + v}, kMagnetWide);
                }
            }
        }
    }
    return out;
}

struct Bin {
    int nx, ny, units, columns, rows;
    bool lip, label, scoop, magnets;

    [[nodiscard]] double Width() const { return nx * kPitch - kPlay; }
    [[nodiscard]] double Depth() const { return ny * kPitch - kPlay; }
    [[nodiscard]] double Top() const { return units * kStep; }
    [[nodiscard]] Vec2 Middle() const { return {0.5 * nx * kPitch, 0.5 * ny * kPitch}; }
    [[nodiscard]] double FloorTop() const { return kFoot + kFloor; }
    /// Where the walls begin to grow thicker, to carry the lip
    [[nodiscard]] double WallTop() const { return lip ? Top() - (kLipDeep - kWall) : Top(); }
    [[nodiscard]] Outline Inside(double wall) const {
        return Outline().Rectangle(Middle(), Width() - 2.0 * wall, Depth() - 2.0 * wall, std::max(kCorner - wall, 0.5));
    }
};

void CutCompartments(PartMaker& maker, const std::string& body, const Bin& b) {
    const double width = (b.Width() - (b.columns + 1) * kWall) / b.columns;
    const double depth = (b.Depth() - (b.rows + 1) * kWall) / b.rows;
    Outline rooms;
    for (int column = 0; column < b.columns; ++column) {
        for (int row = 0; row < b.rows; ++row) {
            const Vec2 middle{0.5 * kPlay + kWall + column * (width + kWall) + 0.5 * width, 0.5 * kPlay + kWall + row * (depth + kWall) + 0.5 * depth};
            rooms.Rectangle(middle, width, depth, kCorner - kWall);
        }
    }
    maker.Cut("Compartments", body, LevelAt(b.FloorTop()), rooms, b.WallTop() - b.FloorTop());
    if (b.lip) {
        maker.Cut("Below the lip", body, LevelAt(b.WallTop()), b.Inside(kWall), b.Top() - b.WallTop(), kSlant);
        maker.Cut("Lip 1", body, LevelAt(b.Top()), b.Inside(kLipDeep), kLipLow, -kSlant);
        maker.Cut("Lip 2", body, LevelAt(b.Top() + kLipLow), b.Inside(kLipDeep - kLipLow), kLipMiddle);
        maker.Cut("Lip 3", body, LevelAt(b.Top() + kLipLow + kLipMiddle), b.Inside(kLipDeep - kLipLow), kLipTop, -kSlant);
    }
}

/// A shelf for a label at the back of each row, and a round floor at the front to get small things out
void AddComforts(PartMaker& maker, const std::string& body, const Bin& b) {
    const double left = 0.5 * kPlay + 0.5 * kWall;
    const double length = b.Width() - kWall;
    const double depth = (b.Depth() - (b.rows + 1) * kWall) / b.rows;
    const Plane3 side{{left, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    const double high = b.WallTop() - b.FloorTop();
    Outline labels;
    Outline scoops;
    const double shelf = std::min({12.0, high - 1.0, 0.5 * depth});
    const double round = std::min({15.0, 0.7 * high, 0.4 * depth});
    for (int row = 0; row < b.rows; ++row) {
        const double front = 0.5 * kPlay + kWall + row * (depth + kWall);
        const double back = front + depth;
        labels.Polygon({{back, b.WallTop()}, {back - shelf, b.WallTop()}, {back - shelf, b.WallTop() - 1.0}, {back, b.WallTop() - shelf - 1.0}});
        scoops.HollowCorner({front, b.FloorTop()}, round);
    }
    if (b.label) {
        maker.Add("Label shelf", body, side, labels, length);
    }
    if (b.scoop) {
        maker.Add("Scoop", body, side, scoops, length);
    }
}

void MakeBin(PartMaker& maker, const Bin& b) {
    const double lip = b.lip ? kLipLow + kLipMiddle + kLipTop : 0.0;
    const auto body = maker.Extrude("Bin", LevelAt(kFoot), Outline().Rectangle(b.Middle(), b.Width(), b.Depth(), kCorner), b.Top() + lip - kFoot);
    const double narrow = kPitch - kPlay - 2.0 * kFootTop;
    const double narrowCorner = kCorner - kFootTop;
    maker.Add("Feet 1", body, Below(kFoot), Squares(b.nx, b.ny, kPitch - kPlay, kCorner, true), kFootTop, kSlant);
    maker.Add("Feet 2", body, Below(kFootLow + kFootMiddle), Squares(b.nx, b.ny, narrow, narrowCorner, true), kFootMiddle);
    maker.Add("Feet 3", body, Below(kFootLow), Squares(b.nx, b.ny, narrow, narrowCorner, true), kFootLow, kSlant);
    CutCompartments(maker, body, b);
    AddComforts(maker, body, b);
    if (b.label || b.scoop) { // Their ends are straight, and the corners of the bin are round.
        maker.Keep("Round corners", body, LevelAt(0.0), Outline().Rectangle(b.Middle(), b.Width(), b.Depth(), kCorner), b.Top() + lip);
    }
    if (b.magnets) {
        maker.Cut("Magnet holes", body, LevelAt(0.0), Magnets(b.nx, b.ny), kMagnetDeep);
    }
}

} // namespace

Design GridBin(const Answers& answers, const ICommandSession& /*session*/) {
    const Bin b{answers.Count("width"),   answers.Count("depth"), answers.Count("height"),    answers.Count("columns"),
                answers.Count("rows"),    answers.Yes("lip"),     answers.Yes("label"),       answers.Yes("scoop"),
                answers.Yes("magnets")};
    if (b.nx * b.ny > kMostSquares) {
        throw TradeError("A bin can have at most " + std::to_string(kMostSquares) + " squares");
    }
    const double least = 2.0 * kCorner + 4.0;
    if ((b.Width() - (b.columns + 1) * kWall) / b.columns < least || (b.Depth() - (b.rows + 1) * kWall) / b.rows < least) {
        throw TradeError("The compartments would be too narrow. Use fewer of them, or a larger bin");
    }
    if (b.WallTop() - b.FloorTop() < 4.0) {
        throw TradeError("The bin is too low. It needs 2 steps of height, or no lip");
    }
    const std::string size = std::to_string(b.nx) + " x " + std::to_string(b.ny) + " x " + std::to_string(b.units);
    Part part;
    part.name = "Bin " + size;
    part.material = "PLA";
    part.appearance = "plastic_matte_white";
    part.color = {0.36, 0.55, 0.72};
    part.make = [b](PartMaker& maker) { MakeBin(maker, b); };
    DesignMaker maker("Bin " + size);
    maker.Place(std::move(part), "Bin " + size, {});
    return maker.Take("The bin is " + Mm(b.Width()) + " x " + Mm(b.Depth()) + " mm and fits every Gridfinity baseplate. Print it as it stands.");
}

Design GridBaseplate(const Answers& answers, const ICommandSession& /*session*/) {
    const double width = answers.Number("width");
    const double depth = answers.Number("depth");
    const bool magnets = answers.Yes("magnets");
    const int nx = static_cast<int>(std::floor(width / kPitch + 1.0e-6));
    const int ny = static_cast<int>(std::floor(depth / kPitch + 1.0e-6));
    if (nx < 1 || ny < 1) {
        throw TradeError("The drawer has to be at least 42 mm wide and deep");
    }
    if (nx * ny > kMostSquares) {
        throw TradeError("A baseplate can have at most " + std::to_string(kMostSquares) + " squares. Make two");
    }
    Part part;
    part.name = "Baseplate " + std::to_string(nx) + " x " + std::to_string(ny);
    part.material = "PLA";
    part.appearance = "plastic_matte_black";
    part.color = {0.30, 0.32, 0.35};
    part.make = [=](PartMaker& maker) {
        constexpr double kLess = 0.4; // The full height would leave a sharp edge between two squares.
        const double under = magnets ? kMagnetDeep + 0.8 : 0.0;
        const double wide = kPitch - 2.0 * kLess;
        const double narrow = kPitch - 2.0 * kFootTop;
        const double top = under + kLipLow + kFootMiddle + kFootTop - kLess;
        const Vec2 middle{0.5 * nx * kPitch, 0.5 * ny * kPitch};
        const auto body = maker.Extrude("Baseplate", LevelAt(0.0), Outline().Rectangle(middle, width, depth, std::min(4.0, 0.1 * width)), top);
        maker.Cut("Pockets 1", body, Below(top), Squares(nx, ny, wide, 4.0 - kLess, true), kFootTop - kLess, kSlant);
        maker.Cut("Pockets 2", body, Below(under + kLipLow + kFootMiddle), Squares(nx, ny, narrow, 4.0 - kFootTop, true), kFootMiddle);
        maker.Cut("Pockets 3", body, Below(under + kLipLow), Squares(nx, ny, narrow, 4.0 - kFootTop, true), kLipLow, kSlant);
        if (magnets) {
            maker.Cut("Magnet holes", body, LevelAt(under - kMagnetDeep), Magnets(nx, ny), kMagnetDeep);
        }
    };
    const std::string name = part.name;
    DesignMaker maker(name);
    maker.Place(std::move(part), name, {});
    std::string note = std::to_string(nx) + " x " + std::to_string(ny) + " squares fill the drawer";
    const double sides = 0.5 * (width - nx * kPitch);
    const double ends = 0.5 * (depth - ny * kPitch);
    note += sides > 0.05 || ends > 0.05 ? ", with a border of " + Mm(sides) + " mm at the sides and " + Mm(ends) + " mm at the front and back." : ".";
    return maker.Take(note + " If it is larger than your printer, use Split for Bed.");
}

} // namespace spark3d::trade
