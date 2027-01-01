// Parts that people buy for drones, model airplanes and model rockets. Their values are in core/hobby.
#include "hobby_shapes.hpp"
#include "library_rows.hpp"
#include "spark3d/hobby/hobby_parts.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::generators::tables {

namespace {

using parts::Made;

/// "iFlight" becomes "iflight", and "Bambu Lab" becomes "bambu-lab".
std::string IdOf(std::string_view maker) {
    std::string id;
    for (const char c : maker) {
        const auto letter = static_cast<unsigned char>(c);
        id += std::isalnum(letter) != 0 ? static_cast<char>(std::tolower(letter)) : '-';
    }
    return id;
}

/// "a, b and c"
std::string Listed(const std::vector<std::string>& texts) {
    std::string out;
    for (std::size_t i = 0; i < texts.size(); ++i) {
        out += (i == 0 ? "" : i + 1 == texts.size() ? " and "
                                                    : ", ") +
               texts[i];
    }
    return out;
}
std::string With(std::string_view before, const std::optional<double>& value, std::string_view after) {
    return value ? std::string(before) + Short(*value) + std::string(after) : std::string();
}
std::string Cells(int least, int most) {
    return least <= 0 ? std::string() : ", " + (least == most ? std::string() : std::to_string(least) + "S to ") + std::to_string(most) + "S";
}
std::string BoxText(const hobby::Size& size) {
    return size.height ? SizeNote({size.length, size.width, *size.height}) : SizeNote({size.length, size.width});
}
void AddUnknownHeight(std::vector<std::string>& usual, const hobby::Size& size) {
    if (!size.height) {
        usual.emplace_back("the height");
    }
}

/// What the library says about one kind of part.
template <class Part>
struct Kind {
    std::string id; // Of the families, before the maker
    std::string name;
    LibraryGroup group;
    std::function<bool(const Part&)> isOne;
    std::function<std::string(const Part&)> size;  // For the list
    std::function<std::string(const Part&)> about; // For the parts list
    std::function<std::vector<std::string>(const Part&)> drawnAsUsual;
    Made (*shape)(const Part&);
};

/// One family for each maker, in the order of the table.
template <class Part>
void Add(Families& all, std::span<const Part> table, const Kind<Part>& kind) {
    Families found;
    for (std::size_t i = 0; i < table.size(); ++i) {
        const Part& part = table[i];
        if (!kind.isOne(part)) {
            continue;
        }
        const auto& product = part.product;
        const std::string maker(product.maker);
        auto family = std::find_if(found.begin(), found.end(), [&](const auto& f) { return f.standard == maker; });
        if (family == found.end()) {
            found.push_back(NewFamily("hobby-" + kind.id + "-" + IdOf(maker), kind.name, maker, kind.group, false, {},
                                      [table, shape = kind.shape](const RowValues& v, double) { return shape(table[static_cast<std::size_t>(v.front())]); }));
            family = std::prev(found.end());
        }
        LibrarySize size{std::string(product.model), {static_cast<double>(i)}, {}, kind.size(part) + With(", ", product.weightG, " g")};
        size.bought = std::make_shared<const BoughtPart>(BoughtPart{maker, std::string(product.number.empty() ? product.model : product.number), kind.about(part),
                                                                    std::string(product.source), product.weightG.value_or(0.0) * 1.0e-3,
                                                                    Listed(kind.drawnAsUsual(part))});
        family->sizes.push_back(std::move(size));
    }
    std::move(found.begin(), found.end(), std::back_inserter(all));
}

template <class Part>
bool Every(const Part&) {
    return true;
}

void AddMotors(Families& all) {
    using hobby::Motor;
    for (const auto use : {hobby::MotorUse::Drone, hobby::MotorUse::Airplane}) {
        const bool drone = use == hobby::MotorUse::Drone;
        Add<Motor>(all, hobby::Motors(),
                   {drone ? "drone-motor" : "airplane-motor", drone ? "Drone motor" : "Airplane motor", LibraryGroup::HobbyMotors,
                    [use](const Motor& m) { return m.use == use; }, [](const Motor& m) { return SizeNote({m.diameterMm, m.lengthMm}); },
                    [](const Motor& m) {
                        return "Brushless motor, " + Short(m.turnsPerVolt) + " Kv" + Cells(m.leastCells, m.mostCells) + With(", up to ", m.maxCurrentA, " A") +
                               With(" and ", m.maxPowerW, " W");
                    },
                    [](const Motor& m) {
                        std::vector<std::string> usual;
                        if (!m.shaftMm) {
                            usual.emplace_back("the diameter of the shaft");
                        }
                        if (!m.shaftLengthMm) {
                            usual.emplace_back("the length of the shaft");
                        }
                        if (!m.mountCircleMm) {
                            usual.emplace_back("the bottom, without its holes");
                        }
                        return usual;
                    },
                    parts::HobbyMotor});
    }
    using hobby::GearMotor;
    Add<GearMotor>(all, hobby::GearMotors(),
                   {"gear-motor", "Gear motor", LibraryGroup::HobbyMotors, Every<GearMotor>,
                    [](const GearMotor& m) { return SizeNote({m.lengthMm, m.widthMm, m.heightMm}); },
                    [](const GearMotor& m) {
                        return "Gear motor " + Short(m.ratio) + ":1, " + Short(m.voltage) + " V, " + Short(m.noLoadTurns) + " rpm" +
                               With(", stalls at ", m.stallTorqueKgCm, " kg cm") + With(" and ", m.stallCurrentA, " A");
                    },
                    [](const GearMotor&) { return std::vector<std::string>{"the front, without its holes"}; }, parts::HobbyGearMotor});
}

void AddAirframe(Families& all) {
    using hobby::Propeller;
    Add<Propeller>(all, hobby::Propellers(),
                   {"propeller", "Propeller", LibraryGroup::HobbyAirframe, Every<Propeller>,
                    [](const Propeller& p) { return Short(p.diameterIn) + " x " + Short(p.pitchIn) + " in, " + std::to_string(p.blades) + " blades"; },
                    [](const Propeller& p) {
                        return "Propeller, diameter " + Short(p.diameterIn) + " in, pitch " + Short(p.pitchIn) + " in, " + std::to_string(p.blades) + " blades, for a shaft of " +
                               Short(p.shaftMm) + " mm";
                    },
                    [](const Propeller& p) {
                        std::vector<std::string> usual{"the form of the blades, turning counterclockwise", "the width of the hub"};
                        if (!p.hubMm) {
                            usual.emplace_back("its height");
                        }
                        return usual;
                    },
                    parts::HobbyPropeller});
    Families tubes;
    for (const hobby::Tube& tube : hobby::Tubes()) {
        const auto& product = tube.product;
        const std::string maker(product.maker);
        if (tubes.empty() || tubes.back().standard != maker) {
            tubes.push_back(NewFamily("hobby-carbon-tube-" + IdOf(maker), "Carbon tube", maker, LibraryGroup::HobbyAirframe, false, {}, [](const RowValues& v, double length) { return parts::HobbyTube({{}, v[0], v[1]}, length); }, true));
        }
        LibrarySize size{std::string(product.model), {tube.outsideMm, tube.insideMm}, {100, 200, 300, 400, 500, 750, 1000, 1500, 2000}, "inside " + Short(tube.insideMm) + " mm" + With(", ", product.weightG, " g for 1 m")};
        size.bought = std::make_shared<const BoughtPart>(
            BoughtPart{maker, std::string(product.number.empty() ? product.model : product.number), "Carbon fiber tube, outside " + Short(tube.outsideMm) + " mm, inside " + Short(tube.insideMm) + " mm", std::string(product.source), 0.0, {}, product.weightG.value_or(0.0) * 1.0e-3});
        tubes.back().sizes.push_back(std::move(size));
    }
    std::move(tubes.begin(), tubes.end(), std::back_inserter(all));
}

void AddServos(Families& all) {
    using hobby::Servo;
    Add<Servo>(all, hobby::Servos(),
               {"servo", "Servo", LibraryGroup::HobbyServos, Every<Servo>, [](const Servo& s) { return BoxText(s.size); },
                [](const Servo& s) {
                    return "Servo, " + Short(s.torqueKgCm) + " kg cm and " + Short(s.secondsFor60) + " s for 60 degrees at " + Short(s.voltage) + " V, " +
                           std::string(s.gears) + " gears";
                },
                [](const Servo& s) {
                    const auto ears = parts::EarsOf(s.ears);
                    return std::vector<std::string>{"the end of the shaft",
                                                    s.ears == hobby::ServoEars::None
                                                        ? std::string("the case, without its ears")
                                                        : "the ears, with holes " + Short(ears.apart) + (ears.across > 0.0 ? " x " + Short(ears.across) : "") + " mm apart"};
                },
                parts::HobbyServo});
}

void AddPower(Families& all) {
    using hobby::SpeedController;
    Add<SpeedController>(all, hobby::SpeedControllers(),
                         {"speed-controller", "Speed controller", LibraryGroup::HobbyPower, Every<SpeedController>,
                          [](const SpeedController& c) { return BoxText(c.size); },
                          [](const SpeedController& c) {
                              return "Speed controller, " + (c.motors > 1 ? std::to_string(c.motors) + " x " : std::string()) + Short(c.currentA) + " A, " +
                                     Short(c.burstA) + " A for a short time" + Cells(c.leastCells, c.mostCells) + With(", supplies ", c.supplyVoltage, " V") +
                                     With(" and ", c.supplyCurrentA, " A");
                          },
                          [](const SpeedController&) { return std::vector<std::string>{"the outside, without its wires"}; }, parts::HobbySpeedController});
    using hobby::Battery;
    Add<Battery>(all, hobby::Batteries(),
                 {"battery", "Battery", LibraryGroup::HobbyPower, Every<Battery>, [](const Battery& b) { return BoxText(b.size); },
                  [](const Battery& b) {
                      return std::string(hobby::ChemistryName(b.chemistry)) + " battery, " + std::to_string(b.series) + "S" + std::to_string(b.parallel) + "P, " +
                             Short(b.capacityMah) + " mAh, " + Short(b.series * hobby::VoltagesOf(b.chemistry).nominal) + " V" +
                             With(", up to ", b.mostCurrentA, " A") + (b.plug.empty() ? std::string() : ", " + std::string(b.plug) + " plug");
                  },
                  [](const Battery& b) { return b.isRound ? std::vector<std::string>{"the contact"} : std::vector<std::string>{"the outside, without its wires"}; },
                  parts::HobbyBattery});
    using hobby::PowerPlug;
    Add<PowerPlug>(all, hobby::PowerPlugs(),
                   {"power-plug", "Power plug", LibraryGroup::HobbyPower, Every<PowerPlug>, [](const PowerPlug& p) { return BoxText(p.size); },
                    [](const PowerPlug& p) { return "Power plug, " + Short(p.currentA) + " A, " + Short(p.burstA) + " A for a short time"; },
                    [](const PowerPlug&) { return std::vector<std::string>{"the form inside its outer size"}; }, parts::HobbyPlug});
}

void AddBoards(Families& all) {
    using hobby::Board;
    using hobby::BoardKind;
    struct Named {
        BoardKind kind;
        const char* id;
        const char* name;
    };
    for (const Named& each : {Named{BoardKind::FlightController, "flight-controller", "Flight controller"}, Named{BoardKind::Receiver, "receiver", "Receiver"},
                              Named{BoardKind::Gps, "gps", "GPS"}, Named{BoardKind::Camera, "camera", "Camera"},
                              Named{BoardKind::VideoUnit, "video-unit", "Video unit"}, Named{BoardKind::RemoteId, "remote-id", "Remote ID module"},
                              Named{BoardKind::Altimeter, "altimeter", "Rocket altimeter"}, Named{BoardKind::RemoteControl, "motor-board", "Motor and servo board"},
                              Named{BoardKind::Switch, "switch", "Power switch"}}) {
        Add<Board>(all, hobby::Boards(),
                   {each.id, each.name, LibraryGroup::HobbyElectronics, [kind = each.kind](const Board& b) { return b.kind == kind; },
                    [](const Board& b) { return BoxText(b.size); },
                    [name = std::string(each.name)](const Board& b) {
                        return name + ". " + std::string(b.about) + (b.supply.empty() ? std::string() : ". Supply: " + std::string(b.supply));
                    },
                    [](const Board& b) {
                        std::vector<std::string> usual;
                        AddUnknownHeight(usual, b.size);
                        usual.emplace_back(b.form == hobby::BoardForm::Bare ? "the parts on the board" : "the form inside its outer size");
                        if (!b.holeSpacingMm) {
                            usual.emplace_back("the mounting, without its holes");
                        }
                        return usual;
                    },
                    parts::HobbyBoard});
    }
}

} // namespace

Families HobbyParts() {
    Families all;
    AddMotors(all);
    AddAirframe(all);
    AddServos(all);
    AddPower(all);
    AddBoards(all);
    return all;
}

} // namespace spark3d::generators::tables
