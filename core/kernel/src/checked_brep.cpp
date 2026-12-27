#include "checked_brep.hpp"

#include <BRepTools_ShapeSet.hxx>
#include <BRep_CurveRepresentation.hxx>
#include <BRep_GCurve.hxx>
#include <BRep_TEdge.hxx>
#include <BRep_TFace.hxx>
#include <Geom2d_Circle.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom2d_Ellipse.hxx>
#include <Geom2d_OffsetCurve.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <GeomTools.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_OutOfRange.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_LocationSet.hxx>
#include <TopoDS_TShape.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <ios>
#include <istream>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace spark3d::kernel {

namespace {

void Require(bool isGood) {
    if (!isGood) {
        throw Standard_OutOfRange("a number in the shape names something that does not exist");
    }
}

int WholeNumberIn(std::string_view word) {
    int number = 0;
    const char* end = word.data() + word.size();
    const auto [stop, error] = std::from_chars(word.data(), end, number);
    Require(error == std::errc() && stop == end);
    return number;
}

std::string Word(std::istream& in) {
    std::string word;
    in >> word;
    return word;
}

int Number(std::istream& in) {
    int number = 0;
    in >> number;
    return number;
}

TopAbs_ShapeEnum KindOf(std::string_view word) {
    constexpr std::array<std::string_view, 8> kWords{"Co", "CS", "So", "Sh", "Fa", "Wi", "Ed", "Ve"};
    constexpr std::array kKinds{TopAbs_COMPOUND, TopAbs_COMPSOLID, TopAbs_SOLID, TopAbs_SHELL, TopAbs_FACE, TopAbs_WIRE, TopAbs_EDGE, TopAbs_VERTEX};
    for (std::size_t i = 0; i < kWords.size(); ++i) {
        if (word == kWords[i]) {
            return kKinds[i];
        }
    }
    throw Standard_OutOfRange("the shape has a part of an unknown kind");
}

TopAbs_Orientation OrientationOf(char sign) {
    switch (sign) {
    case '+':
        return TopAbs_FORWARD;
    case '-':
        return TopAbs_REVERSED;
    case 'i':
        return TopAbs_INTERNAL;
    case 'e':
        return TopAbs_EXTERNAL;
    default:
        throw Standard_OutOfRange("the shape has a part of an unknown direction");
    }
}

/// Open CASCADE counts down turn by turn from the ends of a round edge to the first turn, also where the ends are
/// widened by the tolerance. Both have to be small, and the edge needs a size.
void CheckTurns(const opencascade::handle<BRep_CurveRepresentation>& curve, opencascade::handle<Geom2d_Curve> line, double tolerance) {
    constexpr double kMostAngle = 1.0e6;
    while (true) {
        if (const auto trimmed = opencascade::handle<Geom2d_TrimmedCurve>::DownCast(line); !trimmed.IsNull()) {
            line = trimmed->BasisCurve();
        } else if (const auto offset = opencascade::handle<Geom2d_OffsetCurve>::DownCast(line); !offset.IsNull()) {
            line = offset->BasisCurve();
        } else {
            break;
        }
    }
    double radius = 0.0;
    if (const auto circle = opencascade::handle<Geom2d_Circle>::DownCast(line); !circle.IsNull()) {
        radius = circle->Radius();
    } else if (const auto ellipse = opencascade::handle<Geom2d_Ellipse>::DownCast(line); !ellipse.IsNull()) {
        radius = ellipse->MajorRadius();
    } else {
        return;
    }
    double first = 0.0;
    double last = 0.0;
    if (const auto range = opencascade::handle<BRep_GCurve>::DownCast(curve); !range.IsNull()) {
        range->Range(first, last);
    }
    Require(radius > 0.0 && std::abs(first) + std::abs(last) + std::abs(tolerance) / radius < kMostAngle);
}

/// The triangles of a face and the edges on them name points of the mesh. An edge lies on curves.
void CheckPart(const TopoDS_Shape& shape) {
    if (const auto face = opencascade::handle<BRep_TFace>::DownCast(shape.TShape()); !face.IsNull()) {
        const auto& mesh = face->ActiveTriangulation();
        for (int i = 1; !mesh.IsNull() && i <= mesh->NbTriangles(); ++i) {
            for (int corner = 1; corner <= 3; ++corner) {
                const int point = mesh->Triangle(i).Value(corner);
                Require(point >= 1 && point <= mesh->NbNodes());
            }
        }
    }
    const auto edge = opencascade::handle<BRep_TEdge>::DownCast(shape.TShape());
    if (edge.IsNull()) {
        return;
    }
    const auto check = [](const opencascade::handle<Poly_PolygonOnTriangulation>& line, const opencascade::handle<Poly_Triangulation>& mesh) {
        for (int i = 1; !line.IsNull() && !mesh.IsNull() && i <= line->NbNodes(); ++i) {
            Require(line->Node(i) >= 1 && line->Node(i) <= mesh->NbNodes());
        }
    };
    for (const auto& curve : edge->Curves()) {
        if (curve->IsCurveOnSurface()) {
            CheckTurns(curve, curve->PCurve(), edge->Tolerance());
        }
        if (curve->IsCurveOnClosedSurface()) {
            CheckTurns(curve, curve->PCurve2(), edge->Tolerance());
        }
        if (curve->IsPolygonOnTriangulation()) {
            check(curve->PolygonOnTriangulation(), curve->Triangulation());
        }
        if (curve->IsPolygonOnClosedTriangulation()) {
            check(curve->PolygonOnTriangulation2(), curve->Triangulation());
        }
    }
}

/// Goes through the numbers of a mesh in the text, before Open CASCADE makes room for them.
class MeshText {
public:
    MeshText(std::string_view text, std::size_t start) : text_(text), at_(start) {}

    [[nodiscard]] std::size_t At() const { return at_; }

    /// Lines in space, from their title on.
    void SkipLines() {
        Require(Next() == "Polygon3D");
        for (std::size_t line = Count(); line > 0; --line) {
            const std::size_t points = Count();
            const bool hasParameters = Whole() != 0;
            Skip(1 + 3 * points + (hasParameters ? points : 0));
        }
    }

    /// Lines along the triangles of a face.
    void SkipLinesOnMeshes() {
        Require(Next() == "PolygonOnTriangulations");
        for (std::size_t line = Count(); line > 0; --line) {
            const std::size_t points = Count();
            SkipWhole(points);
            Skip(2); // The letter "p" and the distance to the curve
            Skip(Whole() != 0 ? points : 0);
        }
    }

    void SkipMeshes(int version) {
        Require(Next() == "Triangulations");
        for (std::size_t mesh = Count(); mesh > 0; --mesh) {
            const std::size_t points = Count();
            const std::size_t triangles = Count();
            const bool hasPlaces = Whole() != 0;
            const bool hasNormals = version >= TopTools_FormatVersion_VERSION_3 && Whole() != 0;
            Skip(1 + 3 * points + (hasPlaces ? 2 * points : 0));
            SkipWhole(3 * triangles);
            Skip(hasNormals ? 3 * points : 0);
        }
    }

private:
    static constexpr std::string_view kSpaces = " \t\n\v\f\r";

    std::string_view Next() {
        const std::size_t first = text_.find_first_not_of(kSpaces, at_);
        Require(first != std::string_view::npos);
        at_ = std::min(text_.find_first_of(kSpaces, first), text_.size());
        return text_.substr(first, at_ - first);
    }

    int Whole() { return WholeNumberIn(Next()); }

    /// No file has more of anything than it has letters.
    std::size_t Count() {
        const int count = Whole();
        Require(count >= 0 && static_cast<std::size_t>(count) <= text_.size());
        return static_cast<std::size_t>(count);
    }

    void Skip(std::size_t words) {
        for (; words > 0; --words) {
            Next();
        }
    }

    void SkipWhole(std::size_t numbers) {
        for (; numbers > 0; --numbers) {
            Whole();
        }
    }

    std::string_view text_;
    std::size_t at_;
};

/// Open CASCADE reads the geometry, which it checks. This class reads the rest or looks through it beforehand.
class CheckedShapeSet : public BRepTools_ShapeSet {
public:
    TopoDS_Shape ReadShape(std::string_view text) {
        std::istringstream in = StreamOf(std::string(text) + '\n');
        ReadVersion(in);
        ReadLocations(in);
        ReadGeometryAndMeshes(in, text);
        Require(Word(in) == "TShapes");
        count_ = Number(in);
        for (int i = 0; i < count_; ++i) {
            shapes_.push_back(ReadPart(in));
        }
        return ReadReference(in);
    }

private:
    using BRepTools_ShapeSet::ReadGeometry;

    /// Open CASCADE never stops reading a text that ends too early, unless the stream throws.
    static std::istringstream StreamOf(const std::string& text) {
        std::istringstream in(text);
        in.imbue(std::locale::classic());
        in.exceptions(std::ios::badbit | std::ios::failbit | std::ios::eofbit);
        return in;
    }

    static std::size_t Position(std::istream& in) { return static_cast<std::size_t>(std::streamoff(in.tellg())); }

    /// Curves and surfaces stand between the meshes. Open CASCADE gets them alone, with empty meshes in between, so that
    /// it reads only meshes that MeshText has seen, whatever is wrong with the text.
    void ReadGeometryAndMeshes(std::istream& in, std::string_view text) {
        const std::size_t curves = Position(in);
        const std::size_t lines = text.find("Polygon3D", curves);
        Require(lines != std::string_view::npos);
        MeshText edges(text, lines);
        edges.SkipLines();
        edges.SkipLinesOnMeshes();
        const std::size_t surfaces = edges.At();
        const std::size_t meshes = text.find("Triangulations", surfaces);
        Require(meshes != std::string_view::npos);
        MeshText faces(text, meshes);
        faces.SkipMeshes(FormatNb());

        const std::string_view curveText = text.substr(curves, lines - curves);
        const std::string_view surfaceText = text.substr(surfaces, meshes - surfaces);
        Require(curveText.find("Triangulations") == std::string_view::npos && surfaceText.find("Polygon3D") == std::string_view::npos);
        std::string geometry(curveText);
        geometry.append("Polygon3D 0\nPolygonOnTriangulations 0\n").append(surfaceText).append("Triangulations 0\n");
        std::istringstream geometryIn = StreamOf(geometry);
        ReadGeometry(geometryIn);
        geometryIn.exceptions(std::ios::goodbit);
        Require((geometryIn >> std::ws).eof());

        in.seekg(static_cast<std::streamoff>(lines));
        ReadPolygon3D(in);
        ReadPolygonOnTriangulation(in);
        Require(Position(in) == surfaces);
        in.seekg(static_cast<std::streamoff>(meshes));
        ReadTriangulation(in);
        Require(Position(in) == faces.At());
    }

    void ReadVersion(std::istream& in) {
        constexpr std::array<std::string_view, 3> kVersions{
            "CASCADE Topology V1, (c) Matra-Datavision",
            "CASCADE Topology V2, (c) Matra-Datavision",
            "CASCADE Topology V3, (c) Open Cascade",
        };
        std::string line;
        while (true) {
            std::getline(in, line);
            while (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            for (std::size_t i = 0; i < kVersions.size(); ++i) {
                if (line == kVersions[i]) {
                    SetFormatNb(static_cast<int>(i) + 1);
                    return;
                }
            }
        }
    }

    void ReadLocations(std::istream& in) {
        Require(Word(in) == "Locations");
        const int count = Number(in);
        std::vector<TopLoc_Location> places;
        for (int i = 0; i < count; ++i) {
            TopLoc_Location place;
            const int kind = Number(in);
            Require(kind == 1 || kind == 2);
            if (kind == 1) {
                std::array<double, 12> m{};
                for (double& value : m) {
                    GeomTools::GetReal(in, value);
                }
                gp_Trsf move;
                move.SetValues(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11]);
                place = move;
            } else {
                for (int other = Number(in); other != 0; other = Number(in)) {
                    Require(other >= 1 && other <= static_cast<int>(places.size()));
                    place = places[static_cast<std::size_t>(other - 1)].Powered(Number(in)) * place;
                }
            }
            if (!place.IsIdentity() && ChangeLocations().Index(place) == 0) {
                places.push_back(place);
                Require(ChangeLocations().Add(place) == static_cast<int>(places.size()));
            }
        }
    }

    TopoDS_Shape ReadPart(std::istream& in) {
        TopoDS_Shape part;
        const TopAbs_ShapeEnum kind = KindOf(Word(in));
        if (kind == TopAbs_FACE) {
            ReadFace(in, part);
        } else {
            ReadGeometry(kind, in, part);
        }
        const std::string flags = Word(in);
        Require(flags.size() == 7);
        for (TopoDS_Shape child = ReadReference(in); !child.IsNull(); child = ReadReference(in)) {
            AddShapes(part, child);
        }
        const auto isSet = [&flags](std::size_t i) { return flags[i] == '1'; };
        part.Free(isSet(0));
        part.Modified(isSet(1));
        part.Checked(FormatNb() >= TopTools_FormatVersion_VERSION_2 && isSet(2));
        part.Orientable(isSet(3));
        part.Closed(isSet(4));
        part.Infinite(isSet(5));
        part.Convex(isSet(6));
        if (FormatNb() == TopTools_FormatVersion_VERSION_1) {
            Check(kind, part);
        }
        CheckPart(part);
        return part;
    }

    /// Open CASCADE checks the number of the mesh in a face with a surface, but not in a face that is only a mesh.
    void ReadFace(std::istream& in, TopoDS_Shape& face) {
        constexpr int kOnlyMesh = 2;
        const auto start = in.tellg();
        if (Number(in) != kOnlyMesh) {
            in.seekg(start);
            ReadGeometry(TopAbs_FACE, in, face);
            return;
        }
        std::istringstream withoutSurface("0 0 0 0\n2 " + std::to_string(Number(in)) + "\n");
        ReadGeometry(TopAbs_FACE, withoutSurface, face);
        Require(!opencascade::handle<BRep_TFace>::DownCast(face.TShape())->ActiveTriangulation().IsNull());
    }

    /// The parts are numbered from the last one, and a part names only parts before it.
    TopoDS_Shape ReadReference(std::istream& in) {
        const std::string word = Word(in);
        if (word == "*") {
            return {};
        }
        const TopAbs_Orientation orientation = OrientationOf(word.front());
        const int fromLast = WholeNumberIn(std::string_view(word).substr(1));
        Require(fromLast >= 1 && fromLast <= count_);
        const auto index = static_cast<std::size_t>(count_ - fromLast);
        Require(index < shapes_.size());
        TopoDS_Shape shape = shapes_[index];
        shape.Orientation(orientation);
        shape.Location(Locations().Location(Number(in)), false);
        return shape;
    }

    std::vector<TopoDS_Shape> shapes_;
    int count_ = 0;
};

} // namespace

TopoDS_Shape ReadCheckedBrep(std::string_view text) {
    return CheckedShapeSet().ReadShape(text);
}

} // namespace spark3d::kernel
