#include "spark3d/bim/gbxml_writer.hpp"

#include "part_rays.hpp"

#include "spark3d/bim/heat_loss.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <numbers>
#include <set>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

using Loop = std::vector<Vec3>;

std::string Xml(const std::string& text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
        }
    }
    return out;
}

/// Four digits are enough for all that is measured here.
std::string Number(double value) {
    return NumberText(std::round(value * 1e4) / 1e4);
}

struct Line { // Between two corners seen from above, from left to right
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    [[nodiscard]] double At(double x) const { return y0 + (y1 - y0) * (x - x0) / (x1 - x0); }
};

std::vector<Line> LinesOf(const std::vector<Loop>& edges) {
    std::vector<Line> out;
    for (const auto& loop : edges) {
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Vec3& a = loop[i];
            const Vec3& b = loop[(i + 1) % loop.size()];
            if (std::abs(a.x - b.x) > 1e-6) {
                out.push_back(a.x < b.x ? Line{a.x, a.y, b.x, b.y} : Line{b.x, b.y, a.x, a.y});
            }
        }
    }
    return out;
}

/// Divides a floor where the rooms on its other side begin and end. Each piece has three or four corners, counterclockwise.
std::vector<Loop> PiecesOf(const RoomSpace& room, const std::vector<const RoomSpace*>& others, double z) {
    std::vector<Line> lines = LinesOf(room.Edges());
    std::set<double> cuts;
    const auto addCorners = [&](const RoomSpace& of) {
        for (const auto& loop : of.Edges()) {
            for (const auto& p : loop) {
                cuts.insert(p.x);
            }
        }
    };
    addCorners(room);
    for (const auto* other : others) {
        const auto more = LinesOf(other->Edges());
        lines.insert(lines.end(), more.begin(), more.end());
        addCorners(*other);
    }
    for (std::size_t i = 0; i < lines.size(); ++i) {
        for (std::size_t k = i + 1; k < lines.size(); ++k) {
            const double from = std::max(lines[i].x0, lines[k].x0);
            const double to = std::min(lines[i].x1, lines[k].x1);
            const double a = from < to ? lines[i].At(from) - lines[k].At(from) : 0.0;
            const double b = from < to ? lines[i].At(to) - lines[k].At(to) : 0.0;
            if (a * b < 0.0) {
                cuts.insert(from + (to - from) * a / (a - b));
            }
        }
    }
    std::vector<Loop> out;
    for (auto cut = cuts.begin(); cut != cuts.end() && std::next(cut) != cuts.end(); ++cut) {
        const double x0 = *cut;
        const double x1 = *std::next(cut);
        const double middle = (x0 + x1) * 0.5;
        if (x1 - x0 < 1e-3) {
            continue;
        }
        std::vector<Line> across;
        std::copy_if(lines.begin(), lines.end(), std::back_inserter(across), [&](const Line& line) { return line.x0 < middle && line.x1 > middle; });
        std::sort(across.begin(), across.end(), [&](const Line& a, const Line& b) { return a.At(middle) < b.At(middle); });
        for (std::size_t i = 0; i + 1 < across.size(); ++i) {
            const auto& low = across[i];
            const auto& high = across[i + 1];
            if (high.At(middle) - low.At(middle) > 1e-3 && room.HasBelow(middle, (low.At(middle) + high.At(middle)) * 0.5)) {
                Loop piece{{x0, low.At(x0), z}, {x1, low.At(x1), z}, {x1, high.At(x1), z}, {x0, high.At(x0), z}};
                piece.erase(std::unique(piece.begin(), piece.end(), [](const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y) < 1e-3; }), piece.end());
                if (std::hypot(piece.front().x - piece.back().x, piece.front().y - piece.back().y) < 1e-3) {
                    piece.pop_back();
                }
                out.push_back(std::move(piece));
            }
        }
    }
    return out;
}

double AreaOfLoop(const Loop& loop) {
    Vec3 sum;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const Vec3& a = loop[i];
        const Vec3& b = loop[(i + 1) % loop.size()];
        sum = {sum.x + a.y * b.z - a.z * b.y, sum.y + a.z * b.x - a.x * b.z, sum.z + a.x * b.y - a.y * b.x};
    }
    return 0.5 * std::sqrt(sum.x * sum.x + sum.y * sum.y + sum.z * sum.z);
}

class Writer {
public:
    Writer(const IfcDocument& building, const Envelopes& envelopes) : building_(building), envelopes_(envelopes) {
        for (std::size_t i = 0; i < envelopes.rooms.size(); ++i) {
            const auto& id = envelopes.rooms[i].id;
            numbers_[id] = i + 1;
            if (const auto part = building.FindElement(id)) {
                spaces_.emplace(id, RoomSpace(*part));
            }
        }
    }

    std::string Run() {
        for (const auto& room : envelopes_.rooms) {
            for (const auto& face : room.faces) {
                AddFace(room, face);
            }
        }
        std::ostringstream out;
        out << R"(<?xml version="1.0" encoding="UTF-8"?>
<gbXML xmlns="http://www.gbxml.org/schema" version="7.03" temperatureUnit="C" lengthUnit="Meters" areaUnit="SquareMeters" volumeUnit="CubicMeters" useSIUnitsForResults="true">
<Campus id="campus-1">
)";
        const SitePlace site = building_.Site().value_or(SitePlace{});
        out << "<Location><ZipcodeOrPostalCode>00000</ZipcodeOrPostalCode><Longitude>" << Number(site.longitude) << "</Longitude><Latitude>" << Number(site.latitude)
            << "</Latitude><CADModelAzimuth>" << Number(site.north) << "</CADModelAzimuth></Location>\n";
        double area = 0.0;
        for (const auto& room : envelopes_.rooms) {
            area += room.area;
        }
        out << "<Building id=\"building-1\" buildingType=\"Unknown\"><Name>" << Xml(building_.ProjectName()) << "</Name><Area>" << Number(area) << "</Area>\n";
        WriteLevels(out);
        WriteRooms(out);
        out << "</Building>\n" << surfaces_.str() << "</Campus>\n" << constructions_.str() << windowTypes_.str();
        for (const auto& room : envelopes_.rooms) {
            const auto part = building_.FindElement(room.id);
            const double warm = part ? RoomTemperatureOf(*part, 20.0) : 20.0;
            out << "<Zone id=\"zone-" << numbers_.at(room.id) << "\"><Name>" << Xml(room.name) << "</Name><DesignHeatT unit=\"C\">" << Number(warm) << "</DesignHeatT></Zone>\n";
        }
        out << "</gbXML>\n";
        return out.str();
    }

private:
    void WriteLevels(std::ostringstream& out) {
        const auto& levels = building_.Levels();
        for (std::size_t i = 0; i < levels.size(); ++i) {
            levels_[levels[i].globalId] = i + 1;
            out << "<BuildingStorey id=\"level-" << i + 1 << "\"><Name>" << Xml(levels[i].name) << "</Name><Level>" << Number(levels[i].elevationMeters) << "</Level></BuildingStorey>\n";
        }
    }

    void WriteRooms(std::ostringstream& out) {
        for (const auto& room : envelopes_.rooms) {
            const auto number = numbers_.at(room.id);
            const auto level = levels_.find(room.level);
            out << "<Space id=\"space-" << number << "\" zoneIdRef=\"zone-" << number << '"';
            if (level != levels_.end()) {
                out << " buildingStoreyIdRef=\"level-" << level->second << '"';
            }
            out << "><Name>" << Xml(room.name) << "</Name><Area>" << Number(room.area) << "</Area><Volume>" << Number(room.volume) << "</Volume></Space>\n";
        }
    }

    static bool IsHole(const EnvelopePatch& patch) {
        return patch.kind == IfcElementType::Door || patch.kind == IfcElementType::Window || patch.kind == IfcElementType::CurtainWall;
    }

    void AddFace(const RoomEnvelope& room, const EnvelopeFace& face) {
        // Between two rooms there is one surface. The floor and the ceiling of a room can be divided, each in its own way.
        if (face.behind == Behind::Room && numbers_.at(face.room) < numbers_.at(room.id)) {
            return;
        }
        if (face.side == EnvelopeFace::Side::Wall) {
            AddSurface(room, face, face.outline.front());
            return;
        }
        std::vector<const RoomSpace*> others;
        std::string most; // What is behind the largest part
        double largest = 0.0;
        double all = 0.0;
        for (const auto& each : room.faces) {
            if (each.side != face.side) {
                continue;
            }
            all += each.area;
            if (each.behind == Behind::Room) {
                others.push_back(&spaces_.at(each.room));
            }
            if (each.area > largest) {
                largest = each.area;
                most = KeyOf(each);
            }
        }
        if (face.outline.size() == 1 && largest > 0.95 * all) {
            if (KeyOf(face) == most) {
                AddSurface(room, face, face.outline.front());
            }
            return;
        }
        for (auto piece : PiecesOf(spaces_.at(room.id), others, face.outline.front().front().z)) {
            Vec3 middle;
            for (const Vec3& p : piece) {
                middle.x += p.x / static_cast<double>(piece.size());
                middle.y += p.y / static_cast<double>(piece.size());
            }
            const auto other = std::find_if(room.faces.begin(), room.faces.end(), [&](const EnvelopeFace& each) {
                return each.side == face.side && each.behind == Behind::Room && spaces_.at(each.room).HasBelow(middle.x, middle.y);
            });
            const bool isHere = other != room.faces.end() ? &*other == &face : IsMainElsewhere(room, face);
            if (isHere && AreaOfLoop(piece) > 0.05) {
                if (face.side == EnvelopeFace::Side::Floor) {
                    std::reverse(piece.begin(), piece.end());
                }
                AddSurface(room, face, piece);
            }
        }
    }

    static std::string KeyOf(const EnvelopeFace& face) { return std::to_string(static_cast<int>(face.behind)) + face.room; }

    /// Takes the places without a room: the ground or the air with the larger part, or else the largest room, because
    /// these places are on walls then.
    static bool IsMainElsewhere(const RoomEnvelope& room, const EnvelopeFace& face) {
        return std::none_of(room.faces.begin(), room.faces.end(), [&](const EnvelopeFace& each) {
            const bool isRoom = each.behind == Behind::Room;
            const bool isOwnRoom = face.behind == Behind::Room;
            const bool isBefore = isRoom != isOwnRoom ? isOwnRoom : each.area > face.area || (each.area == face.area && &each < &face);
            return &each != &face && each.side == face.side && isBefore;
        });
    }

    static const char* KindOf(const EnvelopeFace& face) {
        if (face.isOpen) {
            return "Air";
        }
        switch (face.side) {
        case EnvelopeFace::Side::Wall: return face.behind == Behind::Room ? "InteriorWall" : face.behind == Behind::Ground ? "UndergroundWall" : "ExteriorWall";
        case EnvelopeFace::Side::Floor: return face.behind == Behind::Room ? "InteriorFloor" : face.behind == Behind::Ground ? "SlabOnGrade" : "RaisedFloor";
        case EnvelopeFace::Side::Ceiling: break;
        }
        return face.behind == Behind::Room ? "Ceiling" : "Roof";
    }

    void AddSurface(const RoomEnvelope& room, const EnvelopeFace& face, const Loop& outline) {
        double heat = 0.0;
        double area = 0.0;
        for (const auto& patch : face.patches) {
            if (!IsHole(patch)) {
                heat += patch.area * patch.u;
                area += patch.area;
            }
        }
        constexpr double kOnlyAir = 3.8; // W/(m2 K) of the air on both sides, where there is nothing else
        surfaces_ << "<Surface id=\"surface-" << ++surfaceCount_ << "\" surfaceType=\"" << KindOf(face) << "\" constructionIdRef=\""
                  << Construction(area > 0.0 && !face.isOpen ? heat / area : kOnlyAir) << "\"><AdjacentSpaceId spaceIdRef=\"space-" << numbers_.at(room.id) << "\"/>";
        if (face.behind == Behind::Room) {
            surfaces_ << "<AdjacentSpaceId spaceIdRef=\"space-" << numbers_.at(face.room) << "\"/>";
        }
        WriteGeometry(face.out, outline);
        std::set<std::string> done;
        for (const auto& patch : face.patches) {
            if (IsHole(patch) && face.side == EnvelopeFace::Side::Wall && done.insert(patch.parts.front()).second) {
                AddOpening(face, outline, patch);
            }
        }
        surfaces_ << "</Surface>\n";
    }

    void WriteGeometry(const Vec3& out, const Loop& outline) {
        const double azimuth = std::abs(out.z) > 0.5 ? 0.0 : std::fmod(std::atan2(out.x, out.y) * 180.0 / std::numbers::pi + 360.0, 360.0);
        const double tilt = std::acos(std::clamp(out.z, -1.0, 1.0)) * 180.0 / std::numbers::pi;
        double width = 0.0;
        double height = 0.0;
        if (std::abs(out.z) > 0.5) {
            const auto [left, right] = std::minmax_element(outline.begin(), outline.end(), [](const Vec3& a, const Vec3& b) { return a.x < b.x; });
            width = right->x - left->x;
        } else {
            width = std::hypot(outline[1].x - outline[0].x, outline[1].y - outline[0].y) + std::hypot(outline[2].x - outline[1].x, outline[2].y - outline[1].y);
        }
        height = width > 0.0 ? AreaOfLoop(outline) / width : 0.0;
        surfaces_ << "<RectangularGeometry><Azimuth>" << Number(azimuth) << "</Azimuth>";
        WritePoint(outline.front());
        surfaces_ << "<Tilt>" << Number(tilt) << "</Tilt><Height>" << Number(height) << "</Height><Width>" << Number(width) << "</Width></RectangularGeometry><PlanarGeometry><PolyLoop>";
        for (const auto& p : outline) {
            WritePoint(p);
        }
        surfaces_ << "</PolyLoop></PlanarGeometry>";
    }

    void WritePoint(const Vec3& p) {
        surfaces_ << "<CartesianPoint><Coordinate>" << Number(p.x) << "</Coordinate><Coordinate>" << Number(p.y) << "</Coordinate><Coordinate>" << Number(p.z)
                  << "</Coordinate></CartesianPoint>";
    }

    /// The door or window on the inner side of the wall
    void AddOpening(const EnvelopeFace& face, const Loop& outline, const EnvelopePatch& patch) {
        const auto part = building_.FindElement(patch.parts.front());
        if (!part) {
            return;
        }
        const Vec3& a = outline[0];
        const auto last = std::find_if(outline.begin(), outline.end(), [&](const Vec3& p) { return std::hypot(p.x - a.x, p.y - a.y) > 1e-6; });
        if (last == outline.end()) {
            return;
        }
        const double length = std::hypot(last->x - a.x, last->y - a.y);
        const Vec3 along{(last->x - a.x) / length, (last->y - a.y) / length, 0.0};
        const auto [low, high] = std::minmax_element(outline.begin(), outline.end(), [](const Vec3& p, const Vec3& q) { return p.z < q.z; });
        double from = 1e300;
        double to = -1e300;
        for (const Vec3& p : CornersOf(*part)) {
            const double at = (p.x - a.x) * along.x + (p.y - a.y) * along.y;
            from = std::min(from, at);
            to = std::max(to, at);
        }
        constexpr double kEdge = 0.01; // An opening has to lie within its wall.
        from = std::max(from, kEdge);
        to = std::min(to, length - kEdge);
        const double bottom = std::max(part->bounds.min.z, low->z + kEdge);
        const double top = std::min(part->bounds.max.z, high->z - kEdge);
        if (to - from < 0.02 || top - bottom < 0.02) {
            return;
        }
        const auto at = [&](double u, double z) { return Vec3{a.x + along.x * u, a.y + along.y * u, z}; };
        Loop loop{at(from, bottom), at(to, bottom), at(to, top), at(from, top)};
        if (std::abs(outline[1].z - outline[0].z) > 1e-6) { // The wall begins with an upright edge.
            std::reverse(loop.begin(), loop.end());
        }
        const bool isDoor = part->type == IfcElementType::Door;
        surfaces_ << "<Opening id=\"opening-" << ++openingCount_ << "\" openingType=\"" << (isDoor ? "NonSlidingDoor" : "FixedWindow") << '"';
        if (isDoor) {
            surfaces_ << " constructionIdRef=\"" << Construction(patch.u) << '"';
        } else {
            surfaces_ << " windowTypeIdRef=\"" << WindowType(patch.u, GlassValue(building_, *part, kSolarGain, 0.5), GlassValue(building_, *part, kLightTransmission, 0.6)) << '"';
        }
        surfaces_ << "><Name>" << Xml(part->name) << "</Name>";
        WriteGeometry(face.out, loop);
        surfaces_ << "</Opening>";
    }

    /// Seen from above. Turned windows have their line.
    static Loop CornersOf(const IfcElement& part) {
        if (part.form && part.form->line.size() == 2) {
            return part.form->line;
        }
        const auto& b = part.bounds;
        return {b.min, {b.max.x, b.min.y, 0.0}, b.max, {b.min.x, b.max.y, 0.0}};
    }

    std::string Construction(double u) {
        const std::string value = Number(u);
        const auto [known, isNew] = constructionIds_.emplace(value, "construction-" + std::to_string(constructionIds_.size() + 1));
        if (isNew) {
            constructions_ << "<Construction id=\"" << known->second << "\"><U-value unit=\"WPerSquareMeterK\">" << value << "</U-value><Name>U " << value << "</Name></Construction>\n";
        }
        return known->second;
    }

    std::string WindowType(double u, double sun, double light) {
        const std::string value = Number(u) + ", g " + Number(sun) + ", " + Number(light);
        const auto [known, isNew] = windowIds_.emplace(value, "window-" + std::to_string(windowIds_.size() + 1));
        if (isNew) {
            windowTypes_ << "<WindowType id=\"" << known->second << "\"><Name>U " << value << "</Name><U-value unit=\"WPerSquareMeterK\">" << Number(u)
                         << "</U-value><SolarHeatGainCoeff unit=\"Fraction\" solarIncidentAngle=\"0\">" << Number(sun)
                         << "</SolarHeatGainCoeff><Transmittance unit=\"Fraction\" type=\"Visible\" surfaceType=\"Both\">" << Number(light) << "</Transmittance></WindowType>\n";
        }
        return known->second;
    }

    const IfcDocument& building_;
    const Envelopes& envelopes_;
    std::unordered_map<std::string, std::size_t> numbers_; // Of the rooms, from 1
    std::unordered_map<std::string, std::size_t> levels_;
    std::unordered_map<std::string, RoomSpace> spaces_;
    std::map<std::string, std::string> constructionIds_;
    std::map<std::string, std::string> windowIds_;
    std::ostringstream surfaces_;
    std::ostringstream constructions_;
    std::ostringstream windowTypes_;
    int surfaceCount_ = 0;
    int openingCount_ = 0;
};

} // namespace

std::string GbXmlWriter::Text(const IfcDocument& building, const Envelopes& envelopes) {
    return Writer(building, envelopes).Run();
}

Result<bool> GbXmlWriter::Write(const IfcDocument& building, const std::filesystem::path& file) {
    const auto envelopes = EnvelopesOf(building);
    if (!envelopes) {
        return Result<bool>::Failure(envelopes.error);
    }
    std::ofstream out(file, std::ios::binary);
    out << Text(building, envelopes.value);
    out.close();
    return out ? Result<bool>::Success(true) : Result<bool>::Failure("The file could not be written: " + PathText(file));
}

} // namespace spark3d::bim
