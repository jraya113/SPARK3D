// Building bricks with studs, for printing, and models made of them. Studs stand 8 mm apart. A brick is 9.6 mm high and
// a plate a third of that.
#include "answers.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <sstream>
#include <tuple>
#include <utility>

namespace spark3d::trade {

using kernel::Vec2;

namespace {

constexpr double kPitch = 8.0;
constexpr double kPlateHeight = 3.2;
constexpr int kBrickHigh = 3; // In plates
constexpr double kPlay = 0.1; // On each side, between two bricks
constexpr double kStud = 4.8;
constexpr double kStudHigh = 1.7;
constexpr double kWall = 1.5;
constexpr double kTop = 1.0;
constexpr double kTube = 6.51;
constexpr double kPin = 3.2;
constexpr int kLongest = 24;

struct Color {
    const char* name;
    const char* appearance;
    std::array<double, 3> rgb;
};
constexpr std::array kColors{Color{"red", "plastic_red", {0.78, 0.12, 0.10}},     Color{"blue", "plastic_blue", {0.10, 0.30, 0.68}},
                             Color{"yellow", "plastic_yellow", {0.95, 0.78, 0.10}}, Color{"green", "plastic_green", {0.12, 0.52, 0.22}},
                             Color{"white", "plastic_white", {0.93, 0.93, 0.92}},  Color{"black", "plastic_black", {0.10, 0.10, 0.11}},
                             Color{"gray", "plastic_gray", {0.55, 0.57, 0.58}}};

const Color& ColorOf(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name == "grey") {
        name = "gray";
    }
    const auto found = std::find_if(kColors.begin(), kColors.end(), [&](const auto& color) { return name == color.name; });
    if (found == kColors.end()) {
        throw TradeError("There is no color \"" + name + "\". Use red, blue, yellow, green, white, black or gray");
    }
    return *found;
}

/// `across` is never more than `along`.
struct Kind {
    int across = 2;
    int along = 4;
    int high = kBrickHigh;
    bool hasStuds = true;
};

void MakeBrick(PartMaker& maker, const Kind& kind, double fit) {
    const double width = kind.across * kPitch - 2.0 * kPlay;
    const double length = kind.along * kPitch - 2.0 * kPlay;
    const double height = kind.high * kPlateHeight;
    const double ceiling = height - kTop;
    const Vec2 middle{0.5 * kind.across * kPitch, 0.5 * kind.along * kPitch};
    const auto body = maker.Box("Brick", {kPlay, kPlay, 0.0}, {width, length, height});
    maker.Cut("Hollow", body, LevelAt(0.0), Outline().Rectangle(middle, width - 2.0 * kWall, length - 2.0 * kWall), ceiling);
    Outline inside;
    for (int along = 1; along < kind.along; ++along) {
        if (kind.across == 1) {
            inside.Circle({middle.u, along * kPitch}, kPin);
        }
        for (int across = 1; across < kind.across; ++across) {
            inside.Circle({across * kPitch, along * kPitch}, kTube).Circle({across * kPitch, along * kPitch}, kStud);
        }
    }
    if (kind.along > 1) {
        maker.Add(kind.across == 1 ? "Pins" : "Tubes", body, LevelAt(0.0), inside, ceiling);
    }
    if (kind.hasStuds) {
        Outline studs;
        for (int across = 0; across < kind.across; ++across) {
            for (int along = 0; along < kind.along; ++along) {
                studs.Circle({(across + 0.5) * kPitch, (along + 0.5) * kPitch}, kStud + fit);
            }
        }
        maker.Add("Studs", body, LevelAt(height), studs, kStudHigh);
    }
}

Part BrickPart(const Kind& kind, const Color& color, double fit) {
    Part part;
    const char* role = !kind.hasStuds ? "Tile" : kind.high == 1 ? "Plate" : "Brick";
    part.name = std::string(role) + " " + std::to_string(kind.across) + " x " + std::to_string(kind.along) + " " + color.name;
    part.material = "ABS";
    part.appearance = color.appearance;
    part.color = color.rgb;
    part.make = [kind, fit](PartMaker& maker) { MakeBrick(maker, kind, fit); };
    return part;
}

/// A brick in a model. x and y count studs, and z counts plates.
struct Block {
    int x = 0, y = 0, z = 0;
    int wide = 2, deep = 4; // In X and in Y
    int high = kBrickHigh;
    std::string color;
};

/// Fills a rectangle of one layer with bricks that are two studs wide and up to four long. `isShort` starts each row with
/// a short one, so that the joints of two layers do not lie on each other.
void Fill(std::vector<Block>& blocks, int x, int y, int wide, int deep, int layer, bool alongX, bool isShort, const std::string& color) {
    const int length = alongX ? wide : deep;
    const int rows = alongX ? deep : wide;
    for (int row = 0; row < rows; row += 2) {
        const int across = std::min(2, rows - row);
        for (int at = 0; at < length;) {
            const int along = std::min(at == 0 && isShort ? 2 : 4, length - at);
            Block block{x + (alongX ? at : row), y + (alongX ? row : at), layer * kBrickHigh, alongX ? along : across, alongX ? across : along, kBrickHigh, color};
            blocks.push_back(std::move(block));
            at += along;
        }
    }
}

/// "2x4@0,0,0 red; 2x4p@4,0,3 blue": size in X and Y, p for a plate, place in studs and in plates of height, color
std::vector<Block> ReadBlocks(const std::string& text, const std::string& color) {
    std::vector<Block> blocks;
    std::istringstream list(text);
    for (std::string item; std::getline(list, item, ';');) {
        if (item.find_first_not_of(" \t") == std::string::npos) {
            continue;
        }
        std::istringstream words(item);
        words.imbue(std::locale::classic());
        Block block;
        char by = 0;
        char at = 0;
        char comma1 = 0;
        char comma2 = 0;
        words >> block.wide >> by >> block.deep;
        if ((words >> std::ws).peek() == 'p') {
            words.get();
            block.high = 1;
        }
        words >> at >> block.x >> comma1 >> block.y >> comma2 >> block.z;
        if (!words || by != 'x' || at != '@' || comma1 != ',' || comma2 != ',') {
            throw TradeError("\"" + item + "\" is not a brick. Write 2x4@0,0,0 red for each one, with a semicolon between them");
        }
        if (!(words >> block.color)) {
            block.color = color;
        }
        const int most = std::max(block.wide, block.deep);
        if (std::min(block.wide, block.deep) < 1 || most > kLongest || block.z < 0 || std::max({std::abs(block.x), std::abs(block.y), block.z}) > 1000) {
            throw TradeError("\"" + item + "\" is too large, or lies below the ground");
        }
        blocks.push_back(std::move(block));
    }
    if (blocks.empty()) {
        throw TradeError("Write the bricks of the model, such as 2x4@0,0,0 red; 2x4@2,0,3 blue");
    }
    return blocks;
}

std::vector<Block> Layout(const Answers& answers) {
    const std::string shape = answers.Text("shape");
    const std::string color = answers.Text("color");
    if (shape == "Own list") {
        return ReadBlocks(answers.Text("list"), color);
    }
    const int width = answers.Count("width");
    const int depth = answers.Count("depth");
    const int layers = answers.Count("layers");
    std::vector<Block> blocks;
    for (int layer = 0; layer < layers; ++layer) {
        const bool odd = layer % 2 == 1;
        if (shape == "Wall") {
            Fill(blocks, 0, 0, width, depth, layer, true, odd, color);
        } else if (shape == "Tower") {
            if (width < 6 || depth < 6) {
                throw TradeError("A tower is at least 6 studs wide and deep");
            }
            // The walls take turns at the corners, which ties them together.
            const int in = odd ? 2 : 0;
            Fill(blocks, in, 0, width - 2 * in, 2, layer, true, false, color);
            Fill(blocks, in, depth - 2, width - 2 * in, 2, layer, true, false, color);
            Fill(blocks, 0, 2 - in, 2, depth - 4 + 2 * in, layer, false, false, color);
            Fill(blocks, width - 2, 2 - in, 2, depth - 4 + 2 * in, layer, false, false, color);
        } else if (shape == "Steps") {
            Fill(blocks, 2 * layer, 0, 2 * (layers - layer), depth, layer, !odd, false, color);
        } else {
            throw TradeError("There is no shape \"" + shape + "\"");
        }
        if (blocks.size() > kMostPlaced) {
            throw TradeError("This would have more than " + std::to_string(kMostPlaced) + " bricks");
        }
    }
    return blocks;
}

/// From the ground up, as someone would build it. Fails when two bricks are in one place. Returns how many bricks
/// neither stand on the ground nor on another one.
int Check(std::vector<Block>& blocks) {
    std::stable_sort(blocks.begin(), blocks.end(), [](const Block& a, const Block& b) { return a.z < b.z; });
    std::map<std::tuple<int, int, int>, std::size_t> taken;
    int loose = 0;
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        const auto& b = blocks[i];
        bool stands = b.z == 0;
        for (int x = b.x; x < b.x + b.wide; ++x) {
            for (int y = b.y; y < b.y + b.deep; ++y) {
                stands = stands || taken.contains({x, y, b.z - 1});
                for (int z = b.z; z < b.z + b.high; ++z) {
                    if (const auto [other, isNew] = taken.try_emplace({x, y, z}, i); !isNew) {
                        throw TradeError("Two bricks are in the same place, at " + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z));
                    }
                }
            }
        }
        loose += stands ? 0 : 1;
    }
    return loose;
}

} // namespace

Design Brick(const Answers& answers, const ICommandSession& /*session*/) {
    const int a = answers.Count("width");
    const int b = answers.Count("length");
    const std::string type = answers.Text("type");
    const Kind kind{std::min(a, b), std::max(a, b), type == "Brick" ? kBrickHigh : 1, type != "Tile"};
    Part part = BrickPart(kind, ColorOf(answers.Text("color")), answers.Number("fit"));
    const std::string name = part.name;
    DesignMaker maker(name);
    maker.Place(std::move(part), name, {});
    return maker.Take("Print one first. If it holds too tightly, make the studs smaller by 0.05 mm, and larger if it is loose.");
}

Design BrickModel(const Answers& answers, const ICommandSession& /*session*/) {
    auto blocks = Layout(answers);
    const int loose = Check(blocks);
    const double fit = answers.Number("fit");
    DesignMaker maker("Brick model");
    int number = 0;
    for (const auto& b : blocks) {
        const bool isTurned = b.wide > b.deep;
        const Kind kind{std::min(b.wide, b.deep), std::max(b.wide, b.deep), b.high, true};
        auto place = LevelAt(b.z * kPlateHeight, b.x * kPitch, b.y * kPitch);
        if (isTurned) { // A quarter turn to the left puts the corner on the right.
            place.origin.x += b.wide * kPitch;
            place.xDir = {0.0, 1.0, 0.0};
        }
        Part part = BrickPart(kind, ColorOf(b.color), fit);
        const std::string name = part.name + " no. " + std::to_string(++number);
        maker.Place(std::move(part), name, place);
    }
    std::string note = std::to_string(blocks.size()) + " bricks, in the order in which to build them. Assembly Manual makes the instructions.";
    if (loose > 0) {
        note += loose == 1 ? " One brick has nothing below it." : " " + std::to_string(loose) + " bricks have nothing below them.";
    }
    return maker.Take(note);
}

} // namespace spark3d::trade
