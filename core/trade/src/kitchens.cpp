// A row of kitchen units from their widths, with doors, drawers, a worktop, a sink, a hob and wall units.
// The usual sizes and the way to write the units follow the Cabinet Builder of InventCraft (MIT, see
// THIRD_PARTY_NOTICES.md).
#include "answers.hpp"
#include "panels.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <sstream>

namespace spark3d::trade {

using kernel::Vec3;

void Finished(Part& part, Finish finish) {
    struct Look {
        const char* material;
        const char* appearance;
        std::array<double, 3> color;
    };
    static const std::array<Look, 6> looks{{{"Birch Plywood", "plywood", {0.85, 0.71, 0.51}},
                                            {"Birch Plywood", "paint_white", {0.93, 0.93, 0.90}},
                                            {"Oak, Imported", "wood_oak", {0.75, 0.54, 0.33}},
                                            {"Stainless Steel 304", "brushed_stainless", {0.78, 0.80, 0.82}},
                                            {"Stainless Steel 304", "anodized_black", {0.15, 0.16, 0.17}},
                                            {"", "glass_smoked", {0.11, 0.12, 0.13}}}};
    const auto& look = looks.at(static_cast<std::size_t>(finish));
    part.material = look.material;
    part.appearance = look.appearance;
    part.color = look.color;
}

Part Panel(const std::string& role, const Vec3& size, Finish finish) {
    Part part;
    std::array<double, 3> sizes{size.x, size.y, size.z};
    std::sort(sizes.rbegin(), sizes.rend());
    part.name = role + " " + Mm(sizes[0]) + " x " + Mm(sizes[1]) + " x " + Mm(sizes[2]);
    Finished(part, finish);
    part.make = [role, size](PartMaker& maker) { maker.Box(role, {}, size); };
    return part;
}

namespace {

constexpr double kBack = 6.0;
constexpr double kDoor = 18.0;
constexpr double kGap = 3.0; // Around a door
constexpr double kWorktop = 38.0;
constexpr double kHandle = 22.0; // How far it stands out
constexpr double kWallHeight = 720.0;
constexpr double kWallDepth = 320.0;
constexpr double kAboveWorktop = 520.0;
constexpr double kNarrowest = 150.0;
constexpr double kWidest = 1500.0;

enum class UnitKind { Doors, Drawers, Sink };
struct Unit {
    double width = 0.0;
    UnitKind kind = UnitKind::Doors;
    double x = 0.0;
    [[nodiscard]] double Middle() const { return x + 0.5 * width; }
};

std::vector<Unit> ReadUnits(const std::string& text) {
    std::vector<Unit> units;
    std::istringstream list(text);
    double x = 0.0;
    for (std::string item; std::getline(list, item, ',');) {
        std::erase_if(item, [](unsigned char c) { return std::isspace(c) != 0; });
        if (item.empty()) {
            continue;
        }
        const char last = static_cast<char>(std::tolower(static_cast<unsigned char>(item.back())));
        Unit unit;
        unit.kind = last == 'd' ? UnitKind::Drawers : last == 's' ? UnitKind::Sink : UnitKind::Doors;
        if (unit.kind != UnitKind::Doors) {
            item.pop_back();
        }
        std::istringstream number(item);
        number.imbue(std::locale::classic());
        if (!(number >> unit.width) || !number.eof()) {
            throw TradeError("Type the widths of the units with commas, such as 600d, 600, 800s, 600");
        }
        if (unit.width < kNarrowest || unit.width > kWidest) {
            throw TradeError("A unit is between " + Mm(kNarrowest) + " and " + Mm(kWidest) + " mm wide, not " + Mm(unit.width));
        }
        unit.x = x;
        x += unit.width;
        units.push_back(unit);
    }
    if (units.empty()) {
        throw TradeError("Type the widths of the units, such as 600d, 600, 800s, 600");
    }
    return units;
}

/// Where a carcass stands: its lower left corner at the front
struct Carcass {
    std::string name;
    Vec3 at;
    double width, height, depth;
    bool hasShelf = true;
    bool isOpenOnTop = false; // Two rails in place of the top, so that a sink fits
    double leftDown = 0.0;    // How far a side at the end goes down over the plinth
    double rightDown = 0.0;
};

class KitchenMaker {
public:
    explicit KitchenMaker(const Answers& answers)
        : units_(ReadUnits(answers.Text("units"))),
          height_(answers.Number("height")),
          depth_(answers.Number("depth")),
          plinth_(answers.Number("plinth")),
          board_(answers.Number("board")),
          hasWallUnits_(answers.Yes("wall_units")),
          hasHob_(answers.Yes("hob")),
          length_(units_.back().x + units_.back().width),
          design_("Kitchen " + Mm(length_)) {
        if (height_ < 6.0 * board_ + 150.0 || depth_ < 520.0) {
            throw TradeError("A kitchen unit has to be at least 520 mm deep, and higher than this");
        }
        const auto find = [&](UnitKind kind) { return std::find_if(units_.begin(), units_.end(), [&](const auto& u) { return u.kind == kind; }); };
        if (const auto drawers = find(UnitKind::Drawers); hasHob_ && drawers != units_.end()) {
            hob_ = *drawers;
        }
        if (const auto sink = find(UnitKind::Sink); sink != units_.end()) {
            sink_ = *sink;
        }
        if (hob_ && hob_->width < 600.0) {
            throw TradeError("The hob needs a unit with drawers that is 600 mm wide or more");
        }
        if (sink_ && sink_->width < 400.0) {
            throw TradeError("The sink needs a unit that is 400 mm wide or more");
        }
    }

    Design Make() {
        for (std::size_t i = 0; i < units_.size(); ++i) {
            BaseUnit(i);
        }
        Put(Panel("Plinth", {length_ - 2.0 * board_, 16.0, plinth_ - 2.0}, Finish::Front), "Plinth", {board_, 50.0, 1.0});
        Worktop();
        if (sink_) {
            Sink();
        }
        if (hob_) {
            Hob();
        }
        if (hasWallUnits_) {
            for (std::size_t i = 0; i < units_.size(); ++i) {
                WallUnit(i);
            }
        }
        return design_.Take("Each panel is a part of its own, and equal ones are the same part. Bill of Materials counts them.");
    }

private:
    [[nodiscard]] double WorktopTop() const { return plinth_ + height_ + kWorktop; }
    [[nodiscard]] double WallBottom() const { return WorktopTop() + kAboveWorktop; }
    /// The opening for the bowl: left side, width and the two sides from the front
    struct Bowl {
        double x, width, front, depth;
    };
    [[nodiscard]] Bowl BowlPlace() const {
        const double width = std::min(sink_->width - 160.0, 700.0);
        return {sink_->Middle() - 0.5 * width, width, 70.0, 400.0};
    }

    void Put(Part part, std::string name, const Vec3& at) { design_.Place(std::move(part), std::move(name), LevelAt(at.z, at.x, at.y)); }

    void PutCarcass(const Carcass& c) {
        const double t = board_;
        const double inside = c.width - 2.0 * t;
        const auto put = [&](const char* role, const char* name, const Vec3& size, const Vec3& at) {
            Put(Panel(role, size, Finish::Carcass), c.name + " " + name, {c.at.x + at.x, c.at.y + at.y, c.at.z + at.z});
        };
        put("Side", "left side", {t, c.depth, c.height + c.leftDown}, {0.0, 0.0, -c.leftDown});
        put("Side", "right side", {t, c.depth, c.height + c.rightDown}, {c.width - t, 0.0, -c.rightDown});
        put("Bottom", "bottom", {inside, c.depth - kBack, t}, {t, 0.0, 0.0});
        if (c.isOpenOnTop) {
            put("Rail", "front rail", {inside, 60.0, t}, {t, 0.0, c.height - t});
            put("Rail", "back rail", {inside, 40.0, t}, {t, c.depth - kBack - 40.0, c.height - t});
        } else {
            put("Top", "top", {inside, c.depth - kBack, t}, {t, 0.0, c.height - t});
        }
        put("Back", "back", {inside, kBack, c.height}, {t, c.depth - kBack, 0.0});
        if (c.hasShelf) {
            put("Shelf", "shelf", {inside, c.depth - kBack - 20.0, t}, {t, 20.0, 0.5 * (c.height - t)});
        }
    }

    /// One door, or two on a wide unit, each with a handle where the hand goes: near the top of a base unit, and near
    /// the bottom of a wall unit.
    void PutDoors(const Carcass& c, bool isLow) {
        const int count = c.width <= 600.0 ? 1 : 2;
        const double width = (c.width - kGap * (count + 1)) / count;
        const double height = c.height - 2.0 * kGap;
        for (int i = 0; i < count; ++i) {
            const double x = c.at.x + kGap + i * (width + kGap);
            const std::string name = c.name + " door" + (count > 1 ? " " + std::to_string(i + 1) : "");
            Put(Panel("Door", {width, kDoor, height}, Finish::Front), name, {x, c.at.y - kDoor, c.at.z + kGap});
            const double handleX = x + (i == 0 ? width - 40.0 : 28.0);
            const double handleZ = c.at.z + kGap + (isLow ? 40.0 : height - 200.0);
            Put(Panel("Door handle", {12.0, kHandle, 160.0}, Finish::Handle), name + " handle", {handleX, c.at.y - kDoor - kHandle, handleZ});
        }
    }

    /// Three fronts, a low one on top
    void PutDrawers(const Carcass& c) {
        double top = c.at.z + c.height;
        const std::array<double, 3> shares{0.22, 0.36, 0.42};
        for (std::size_t i = 0; i < shares.size(); ++i) {
            const double height = c.height * shares[i];
            const std::string name = c.name + " drawer " + std::to_string(i + 1);
            Put(Panel("Drawer front", {c.width - 2.0 * kGap, kDoor, height - kGap}, Finish::Front), name,
                {c.at.x + kGap, c.at.y - kDoor, top - height + 0.5 * kGap});
            const double bar = std::min(c.width - 80.0, 400.0);
            Put(Panel("Drawer handle", {bar, kHandle, 12.0}, Finish::Handle), name + " handle",
                {c.at.x + 0.5 * (c.width - bar), c.at.y - kDoor - kHandle, top - 0.35 * height});
            top -= height;
        }
    }

    void BaseUnit(std::size_t i) {
        const auto& unit = units_[i];
        Carcass c{"Base " + std::to_string(i + 1), {unit.x, 0.0, plinth_}, unit.width, height_, depth_};
        c.hasShelf = unit.kind == UnitKind::Doors;
        c.isOpenOnTop = unit.kind == UnitKind::Sink;
        c.leftDown = i == 0 ? plinth_ : 0.0;
        c.rightDown = i + 1 == units_.size() ? plinth_ : 0.0;
        PutCarcass(c);
        unit.kind == UnitKind::Drawers ? PutDrawers(c) : PutDoors(c, false);
    }

    void Worktop() {
        const double front = -kDoor - kHandle;
        const Vec3 size{length_, depth_ - front + 20.0, kWorktop};
        Part top;
        top.name = "Worktop " + Mm(size.x) + " x " + Mm(size.y) + " x " + Mm(size.z);
        Finished(top, Finish::Worktop);
        Outline holes;
        if (sink_) {
            const Bowl bowl = BowlPlace();
            holes.Rectangle({bowl.x + 0.5 * bowl.width, bowl.front + 0.5 * bowl.depth - front}, bowl.width, bowl.depth);
        }
        if (hob_) {
            holes.Rectangle({hob_->Middle(), 285.0 - front}, 560.0, 490.0);
        }
        top.make = [size, holes](PartMaker& maker) {
            const auto body = maker.Box("Worktop", {}, size);
            if (!holes.Sketch().curves.empty()) {
                maker.Cut("Openings", body, LevelAt(0.0), holes, size.z);
            }
        };
        Put(std::move(top), "Worktop", {0.0, front, plinth_ + height_});
    }

    /// A bowl with a rim on the worktop, and a tap behind it. Their origins lie on the worktop.
    void Sink() {
        const Bowl bowl = BowlPlace();
        Part sink;
        sink.name = "Sink " + Mm(bowl.width) + " x " + Mm(bowl.depth);
        Finished(sink, Finish::Steel);
        sink.make = [bowl](PartMaker& maker) {
            const kernel::Vec2 middle{0.5 * bowl.width, 0.5 * bowl.depth};
            const auto body = maker.Box("Rim", {-20.0, -20.0, 0.0}, {bowl.width + 40.0, bowl.depth + 40.0, 2.0});
            maker.Add("Bowl", body, LevelAt(-178.0), Outline().Rectangle(middle, bowl.width, bowl.depth), 178.0);
            maker.Cut("Hollow", body, LevelAt(-177.0), Outline().Rectangle(middle, bowl.width - 2.0, bowl.depth - 2.0), 179.0);
        };
        Put(std::move(sink), "Sink", {bowl.x, bowl.front, WorktopTop()});
        Part tap;
        tap.name = "Tap";
        Finished(tap, Finish::Steel);
        tap.make = [](PartMaker& maker) {
            const auto body = maker.Extrude("Tap", LevelAt(0.0), Outline().Circle({}, 32.0), 300.0);
            maker.Add("Spout", body, LevelAt(270.0), Outline().Rectangle({0.0, -110.0}, 24.0, 220.0), 24.0);
        };
        Put(std::move(tap), "Tap", {bowl.x + 0.5 * bowl.width, bowl.front + bowl.depth + 40.0, WorktopTop()});
    }

    void Hob() {
        Part hob;
        hob.name = "Hob 590 x 520";
        Finished(hob, Finish::Glass);
        hob.make = [](PartMaker& maker) {
            const auto body = maker.Box("Hob", {}, {590.0, 520.0, 6.0});
            Outline rings;
            rings.Circle({155.0, 140.0}, 190.0).Circle({435.0, 140.0}, 150.0).Circle({155.0, 375.0}, 150.0).Circle({435.0, 375.0}, 190.0);
            maker.Add("Rings", body, LevelAt(6.0), rings, 1.0);
        };
        Put(std::move(hob), "Hob", {hob_->Middle() - 295.0, 25.0, WorktopTop()});
    }

    /// Over the hob hangs a hood in place of a cupboard.
    void WallUnit(std::size_t i) {
        const auto& unit = units_[i];
        const double front = depth_ - kWallDepth;
        if (hob_ && hob_->x == unit.x) {
            Part hood;
            hood.name = "Hood " + Mm(unit.width - 6.0);
            Finished(hood, Finish::Steel);
            const double width = unit.width - 6.0;
            hood.make = [width](PartMaker& maker) {
                const auto body = maker.Box("Canopy", {}, {width, kWallDepth + 180.0, 90.0});
                maker.Add("Chimney", body, LevelAt(90.0), Outline().Rectangle({0.5 * width, kWallDepth + 70.0}, 260.0, 220.0), kWallHeight - 90.0);
            };
            Put(std::move(hood), "Hood", {unit.x + 3.0, front - 180.0, WallBottom()});
            return;
        }
        const Carcass c{"Wall " + std::to_string(i + 1), {unit.x, front, WallBottom()}, unit.width, kWallHeight, kWallDepth};
        PutCarcass(c);
        PutDoors(c, true);
    }

    std::vector<Unit> units_;
    double height_, depth_, plinth_, board_;
    bool hasWallUnits_, hasHob_;
    double length_;
    std::optional<Unit> hob_;
    std::optional<Unit> sink_;
    DesignMaker design_;
};

} // namespace

Design Kitchen(const Answers& answers, const ICommandSession& /*session*/) {
    return KitchenMaker(answers).Make();
}

} // namespace spark3d::trade
