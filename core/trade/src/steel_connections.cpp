// Plates that join steel members: at the foot of a column, between two beams, and at the side of a member.
#include "answers.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/bolts.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace spark3d::trade {

using kernel::Plane3;
using kernel::Vec2;
namespace param = document::param;

namespace {

constexpr const char* kSteel = "Steel S235JR";
constexpr std::array<double, 3> kSteelColor{0.55, 0.60, 0.66};

/// From an answer such as "M16"
generators::BoltSize Bolt(const std::string& answer) {
    const auto* size = answer.size() > 1 ? generators::FindBoltSize(std::strtod(answer.c_str() + 1, nullptr)) : nullptr;
    if (!size) {
        throw TradeError("There is no standard bolt " + answer);
    }
    return *size;
}

Vec3 UpOf(const Plane3& plane) { return Cross(plane.normal, plane.xDir); }

Part SteelPart(std::string name, std::function<void(PartMaker&)> make) {
    Part part;
    part.name = std::move(name);
    part.material = kSteel;
    part.color = kSteelColor;
    part.make = std::move(make);
    return part;
}

/// `count` places over a width, evenly
std::vector<double> Spread(int count, double width) {
    std::vector<double> out;
    for (int i = 0; i < count; ++i) {
        out.push_back(count == 1 ? 0.0 : -0.5 * width + i * width / (count - 1));
    }
    return out;
}

/// Two rows of bolts near the long sides of a plate, which leaves the member in the middle free
std::vector<Vec2> TwoRows(int count, double width, double height, double edge) {
    std::vector<Vec2> out;
    for (const double v : {-0.5 * height + edge, 0.5 * height - edge}) {
        for (const double u : Spread(count / 2, width - 2.0 * edge)) {
            out.push_back({u, v});
        }
    }
    return out;
}

/// How far a bolt is from the edge of a plate, so that its washer has room and the steel does not tear out
double EdgeOf(const generators::BoltSize& bolt) { return std::max(1.5 * bolt.clearance, 0.5 * bolt.washerOuter + 2.0); }

/// True when the outline of the face has material in the middle of its side at `at` along `along`. An I-beam has it on
/// its flanges, and not between their tips.
bool HasSide(const ICommandSession& session, const FlatFace& face, const Vec3& along, double at) {
    const Vec3 across = Cross(face.plane.normal, along);
    const auto edges = session.ListEdges(face.body);
    return std::any_of(edges.begin(), edges.end(), [&](const auto& edge) {
        const Vec3 start = edge.info.start - face.plane.origin;
        const Vec3 end = edge.info.end - face.plane.origin;
        const auto isThere = [&](const Vec3& p) { return std::abs(Dot(p, along) - at) < 1.0e-3 && std::abs(Dot(p, face.plane.normal)) < 1.0e-3; };
        return edge.info.curveType == kernel::EdgeCurveType::Line && isThere(start) && isThere(end) && Dot(start, across) * Dot(end, across) < 0.0;
    });
}

/// A triangle on the plate against a side of the column, with the corner at the weld cut off
Part Rib(double leg, double height, double thick) {
    return SteelPart("Rib " + Mm(height) + " x " + Mm(leg) + " x " + Mm(thick), [=](PartMaker& maker) {
        const double notch = std::min(15.0, 0.2 * leg);
        const double tip = std::min(10.0, 0.2 * leg);
        // It lies in the plane of X (away from the column) and Z (up the column).
        const Plane3 side{{0.0, 0.5 * thick, 0.0}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}};
        maker.Extrude("Rib", side, Outline().Polygon({{notch, 0.0}, {leg, 0.0}, {leg, tip}, {tip, height}, {0.0, height}, {0.0, notch}}), thick);
    });
}

/// The face of a body that lies in this plane and looks the same way
std::string FaceAt(const ICommandSession& session, const std::string& body, const Plane3& plane) {
    for (const auto& face : session.ListFaces(body)) {
        if (face.info.surfaceType == kernel::FaceSurfaceType::Plane && Dot(face.info.normal, plane.normal) > 1.0 - 1.0e-9 &&
            std::abs(Dot(face.info.center - plane.origin, plane.normal)) < 1.0e-6) {
            return face.id;
        }
    }
    throw TradeError("The plate has no face for the bolts");
}

Design InPlace(const std::string& name, std::string note) {
    Design design;
    design.name = name;
    design.note = std::move(note);
    design.isInPlace = true;
    return design;
}

void PlaceIn(Design& design, Part part, const Plane3& place) {
    const std::string name = part.name;
    design.parts.push_back(std::move(part));
    design.placed.push_back({design.parts.size() - 1, name, place});
}

std::string Weld(double thick) {
    // Usual practice for a fillet weld all around: about seven tenths of the thinner plate
    return "A weld of " + std::to_string(static_cast<int>(std::ceil(0.7 * std::min(thick, 12.0)))) + " mm all around is usual. ";
}

} // namespace

Design BasePlate(const Answers& answers, const ICommandSession& session) {
    const auto face = FlatFaceOf(session, answers.Face("face"));
    const generators::BoltSize bolt = Bolt(answers.Text("bolt"));
    const double margin = answers.Number("margin");
    const double thick = answers.Number("thickness");
    const int count = 2 * answers.Count("bolts_per_side");
    const double width = face.width + 2.0 * margin;
    const double height = face.height + 2.0 * margin;
    const double edge = EdgeOf(bolt);
    if (margin < edge + 0.5 * bolt.hexWidth) {
        throw TradeError("The plate has to be " + Mm(std::ceil(edge + 0.5 * bolt.hexWidth)) + " mm larger than the column on each side, or a nut has no room");
    }
    Design design = InPlace("Base plate", Weld(thick) + "Weld Symbol notes it on the drawing. The strength is not checked here.");
    const auto holes = TwoRows(count, width, height, edge);
    PlaceIn(design, SteelPart("Base plate " + Mm(width) + " x " + Mm(height) + " x " + Mm(thick), [=](PartMaker& maker) {
                const auto body = maker.Extrude("Base plate", LevelAt(0.0), Outline().Rectangle({}, width, height), thick);
                Outline anchors;
                for (const auto& at : holes) {
                    anchors.Circle(at, bolt.clearance);
                }
                maker.Cut("Anchor holes", body, LevelAt(0.0), anchors, thick);
            }),
            face.plane);
    if (!answers.Yes("ribs")) {
        return design;
    }
    const double leg = margin - 5.0;
    for (const auto& [along, reach] : {std::pair{face.plane.xDir, 0.5 * face.width}, std::pair{UpOf(face.plane), 0.5 * face.height}}) {
        for (const double sign : {-1.0, 1.0}) {
            const Vec3 out = along * sign;
            if (HasSide(session, face, out, reach)) {
                // It stands on the plate, up the column, which is against the way that the face looks.
                PlaceIn(design, Rib(leg, 1.5 * leg, std::max(6.0, 0.5 * thick)), {face.plane.origin + out * reach, face.plane.normal * -1.0, out});
            }
        }
    }
    if (design.placed.size() == 1) {
        throw TradeError("The column has no flat side in the middle, so ribs do not fit. Leave them out, or use Gusset");
    }
    return design;
}

Design EndPlates(const Answers& answers, const ICommandSession& session) {
    const auto face = FlatFaceOf(session, answers.Face("face"));
    const generators::BoltSize bolt = Bolt(answers.Text("bolt"));
    const double margin = answers.Number("margin");
    const double thick = answers.Number("thickness");
    const int count = 2 * answers.Count("bolts_per_side");
    const double width = face.width;
    const double height = face.height + 2.0 * margin;
    const double edge = EdgeOf(bolt);
    if (margin < edge + 0.6 * bolt.hexWidth) {
        throw TradeError("The plates have to be " + Mm(std::ceil(edge + 0.6 * bolt.hexWidth)) + " mm larger than the beam, or the nuts have no room");
    }
    if (width < 2.0 * edge + (count / 2 - 1) * 2.5 * bolt.diameter) {
        throw TradeError("So many bolts do not fit side by side. Use fewer or smaller ones");
    }
    Design design = InPlace("End plates", Weld(thick) + "The next beam begins at the outer plate.");
    const Part plate = SteelPart("End plate " + Mm(width) + " x " + Mm(height) + " x " + Mm(thick), [=](PartMaker& maker) {
        maker.Extrude("End plate", LevelAt(0.0), Outline().Rectangle({}, width, height), thick);
    });
    Plane3 second = face.plane;
    second.origin = second.origin + second.normal * thick;
    PlaceIn(design, plate, face.plane);
    design.placed.push_back({0, plate.name, second});
    Plane3 outside = second;
    outside.origin = outside.origin + outside.normal * thick;
    const auto places = TwoRows(count, width, height, edge);
    design.change = [=](PartMaker& maker, const std::vector<std::string>& bodies) {
        Outline dots;
        for (const auto& at : places) {
            dots.Dot(at);
        }
        document::FeatureNode joint;
        joint.type = document::FeatureType::BoltedJoint;
        joint.name = "Bolts of the end plates";
        joint.referenceFeatureId = maker.Sketch("Bolt places", outside, dots);
        joint.targetBodyId = bodies.at(1);
        joint.toolBodyIds = {bodies.at(0)};
        joint.targetFaceId = FaceAt(maker.Session(), joint.targetBodyId, outside);
        joint.parameters[param::kDiameter] = bolt.diameter;
        maker.Feature(joint);
    };
    return design;
}

Design FinPlate(const Answers& answers, const ICommandSession& session) {
    const auto face = FlatFaceOf(session, answers.Face("face"));
    const generators::BoltSize bolt = Bolt(answers.Text("bolt"));
    const double length = answers.Number("length");
    const double thick = answers.Number("thickness");
    const int count = answers.Count("bolts");
    const double shift = answers.Number("shift");
    const double edge = EdgeOf(bolt);
    const double spacing = std::max(3.0 * bolt.diameter, bolt.washerOuter + 5.0);
    const double height = 2.0 * edge + (count - 1) * spacing;
    if (length < 2.0 * edge) {
        throw TradeError("The plate has to stand out at least " + Mm(std::ceil(2.0 * edge)) + " mm for this bolt");
    }
    if (std::abs(shift) + 0.5 * height > 0.5 * std::max(face.width, face.height)) {
        throw TradeError("The plate is " + Mm(height) + " mm high and does not fit there on the face");
    }
    Design design = InPlace("Fin plate", Weld(thick) + "Bolted Joint joins it to the web of the beam, through its holes.");
    // Along the member. Z of the plate points out of the face.
    Plane3 place = face.plane;
    if (face.height > face.width) {
        place.xDir = UpOf(face.plane);
    }
    place.origin = place.origin + place.xDir * shift;
    PlaceIn(design, SteelPart("Fin plate " + Mm(height) + " x " + Mm(length) + " x " + Mm(thick), [=](PartMaker& maker) {
                const Plane3 side{{0.0, 0.5 * thick, 0.0}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}};
                const auto body = maker.Extrude("Fin plate", side, Outline().Rectangle({0.0, 0.5 * length}, height, length), thick);
                Outline holes;
                for (const double u : Spread(count, height - 2.0 * edge)) {
                    holes.Circle({u, length - edge}, bolt.clearance);
                }
                maker.Cut("Bolt holes", body, side, holes, thick);
            }),
            place);
    return design;
}

} // namespace spark3d::trade
