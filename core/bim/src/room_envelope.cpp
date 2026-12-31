#include "spark3d/bim/room_envelope.hpp"

#include "part_rays.hpp"

#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/picture_places.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kStep = 0.25; // Meters between the lines that look for what is behind
constexpr double kAirGap = 0.18; // m2 K/W of a layer of air: ISO 6946
constexpr double kInside = 0.13; // Of the air at a wall
constexpr double kOutside = 0.04;

bool IsFilling(IfcElementType type) {
    return type == IfcElementType::Door || type == IfcElementType::Window || type == IfcElementType::CurtainWall;
}

struct Found { // Along one line
    Behind behind = Behind::Outside;
    std::size_t room = 0;
    std::vector<std::size_t> parts;
    int gaps = 0;
    double slant = 1.0;

    auto Place() const { return std::pair(behind, room); }
};

class EnvelopeFinder {
public:
    explicit EnvelopeFinder(const IfcDocument& building) : building_(building), parts_(building.Elements()), rays_(building), ground_(GroundHeightOf(building)) {
        for (std::size_t i = 0; i < parts_.size(); ++i) {
            if (parts_[i].type == IfcElementType::Space && parts_[i].phase != BimPhase::Demolished) {
                rooms_.push_back(i);
                spaces_.emplace_back(parts_[i]);
            }
        }
    }

    Result<Envelopes> Run() {
        if (rooms_.empty()) {
            return Result<Envelopes>::Failure("The building has no rooms. Add them with Floor, Roof or Room.");
        }
        for (std::size_t r = 0; r < rooms_.size(); ++r) {
            const auto& part = parts_[rooms_[r]];
            RoomEnvelope room{part.globalId, part.name, part.levelGlobalId, spaces_[r].Area(), 0.0, spaces_[r].Bottom(), {}};
            room.volume = std::min(SolidVolume(part), room.area * (spaces_[r].Top() - spaces_[r].Bottom())); // Less under a sloped roof
            for (const auto& edge : spaces_[r].Edges()) {
                for (std::size_t i = 0; i < edge.size(); ++i) {
                    AddWall(room, r, edge[i], edge[(i + 1) % edge.size()]);
                }
            }
            AddFlat(room, r, EnvelopeFace::Side::Floor);
            AddFlat(room, r, EnvelopeFace::Side::Ceiling);
            if (std::any_of(room.faces.begin(), room.faces.end(), [](const auto& face) { return face.isOpen && face.behind == Behind::Outside; })) {
                open_.push_back("\"" + room.name + "\"");
            }
            out_.rooms.push_back(std::move(room));
        }
        out_.notes.assign(notes_.begin(), notes_.end());
        if (!open_.empty()) {
            out_.notes.push_back("Open to the outside, so the heat that is lost there is missing: " + Few(open_));
        }
        if (!unknown_.empty()) {
            out_.notes.push_back("Not known, so counted with 1 W/(m K): " + Few(unknown_));
        }
        return Result<Envelopes>::Success(std::move(out_));
    }

private:
    /// The first names, and how many more there are
    template <typename Names>
    static std::string Few(const Names& all) {
        constexpr std::size_t kNamed = 5;
        std::string names;
        std::size_t count = 0;
        for (auto name = all.begin(); name != all.end() && count < kNamed; ++name, ++count) {
            names += (names.empty() ? "" : ", ") + *name;
        }
        return names + (all.size() > kNamed ? ", and " + std::to_string(all.size() - kNamed) + " more." : ".");
    }

    [[nodiscard]] std::optional<std::size_t> RoomAt(const Vec3& p, std::size_t without) const {
        for (std::size_t i = 0; i < rooms_.size(); ++i) {
            if (i != without && spaces_[i].Has(p)) {
                return i;
            }
        }
        return std::nullopt;
    }

    /// Goes through the parts one after the other until there is a room or nothing more.
    [[nodiscard]] Found Look(std::size_t room, const Vec3& start, const Vec3& way, double mostGap) const {
        Found out;
        constexpr double kPast = 0.02;
        const auto crossings = rays_.Along(start, way, 12.0);
        double at = 0.0;
        const auto place = [&](double far) { return Vec3{start.x + way.x * far, start.y + way.y * far, start.z + way.z * far}; };
        for (std::size_t next = 0;;) {
            while (next < crossings.size() && crossings[next].to <= at + 1e-6) {
                ++next;
            }
            const bool hasPart = next < crossings.size() && crossings[next].from < at + mostGap;
            const double gap = hasPart ? crossings[next].from - at : mostGap;
            for (double far = kPast; far < std::max(gap, 2.0 * kPast); far += kStep) { // The rooms begin at the parts, or a little behind them.
                if (const auto other = gap > kPast ? RoomAt(place(at + far), room) : std::nullopt) {
                    out.behind = Behind::Room;
                    out.room = *other;
                    return out;
                }
            }
            if (!hasPart) {
                break;
            }
            out.gaps += gap > kPast && !out.parts.empty() ? 1 : 0;
            out.parts.push_back(crossings[next].part);
            out.slant = crossings[next].slant;
            at = std::max(at, crossings[next].to);
        }
        if (out.parts.size() > 1) {
            out.slant = 1.0;
        }
        const Vec3 end = place(at + kPast);
        const bool isBelow = way.z < -0.5 ? end.z < ground_ + 0.5 : end.z < ground_ - 0.05;
        out.behind = isBelow && way.z < 0.5 ? Behind::Ground : Behind::Outside;
        return out;
    }

    void AddWall(RoomEnvelope& room, std::size_t r, const Vec3& a, const Vec3& b) {
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        const double bottom = spaces_[r].Bottom();
        const double height = spaces_[r].Top() - bottom;
        if (length < 0.01 || height < 0.01) {
            return;
        }
        const Vec3 along{(b.x - a.x) / length, (b.y - a.y) / length, 0.0};
        Vec3 out{along.y, -along.x, 0.0};
        const double midX = (a.x + b.x) * 0.5;
        const double midY = (a.y + b.y) * 0.5;
        const bool isTurned = spaces_[r].HasBelow(midX + out.x * 1e-3, midY + out.y * 1e-3);
        if (isTurned) {
            out = {-out.x, -out.y, 0.0};
        }
        const int columns = std::max(2, static_cast<int>(std::ceil(length / kStep)));
        const int rows = std::max(2, static_cast<int>(std::ceil(height / kStep)));
        const double each = length * height / (columns * rows);
        std::vector<std::vector<Found>> found(static_cast<std::size_t>(columns));
        for (int c = 0; c < columns; ++c) {
            const double u = (c + 0.5) * length / columns;
            for (int k = 0; k < rows; ++k) {
                const double z = bottom + (k + 0.5) * height / rows;
                found[static_cast<std::size_t>(c)].push_back(Look(r, {a.x + along.x * u, a.y + along.y * u, z}, out, 0.6));
            }
        }
        // One face for each piece of the wall with the same behind it
        for (int first = 0; first < columns;) {
            const auto place = MostOf(found[static_cast<std::size_t>(first)]);
            int last = first + 1;
            while (last < columns && MostOf(found[static_cast<std::size_t>(last)]) == place) {
                ++last;
            }
            const auto at = [&](int c, double z) { return Vec3{a.x + along.x * length * c / columns, a.y + along.y * length * c / columns, z}; };
            EnvelopeFace face;
            face.out = out;
            face.outline = {{at(first, bottom), at(last, bottom), at(last, bottom + height), at(first, bottom + height)}};
            if (isTurned) {
                std::reverse(face.outline.front().begin(), face.outline.front().end());
            }
            Fill(face, place, {found.begin() + first, found.begin() + last}, each);
            room.faces.push_back(std::move(face));
            first = last;
        }
    }

    void AddFlat(RoomEnvelope& room, std::size_t r, EnvelopeFace::Side side) {
        const bool isFloor = side == EnvelopeFace::Side::Floor;
        const auto& space = spaces_[r];
        const auto& box = parts_[rooms_[r]].bounds;
        const int columns = std::max(2, static_cast<int>(std::ceil(box.SizeX() / kStep)));
        const int rows = std::max(2, static_cast<int>(std::ceil(box.SizeY() / kStep)));
        const double z = isFloor ? space.Bottom() : space.Top();
        std::map<std::pair<Behind, std::size_t>, std::vector<Found>> found;
        std::size_t count = 0;
        const auto standsOnWall = [&](const Found& line) { return std::any_of(line.parts.begin(), line.parts.end(), [&](std::size_t i) { return parts_[i].type == IfcElementType::Wall; }); };
        for (int i = 0; i < columns; ++i) {
            for (int k = 0; k < rows; ++k) {
                const double x = box.min.x + (i + 0.5) * box.SizeX() / columns;
                const double y = box.min.y + (k + 0.5) * box.SizeY() / rows;
                if (space.HasBelow(x, y)) {
                    auto one = Look(r, {x, y, z}, {0.0, 0.0, isFloor ? -1.0 : 1.0}, isFloor ? 1.0 : 10.0);
                    if (standsOnWall(one)) { // The walls of the next level take a little of the floor, which counts for the rooms beside them.
                        continue;
                    }
                    found[one.Place()].push_back(std::move(one));
                    ++count;
                }
            }
        }
        for (const auto& [place, lines] : found) { // Each has the whole outline, but only its share of the area.
            EnvelopeFace face;
            face.side = side;
            face.out = {0.0, 0.0, isFloor ? -1.0 : 1.0};
            for (auto loop : space.Edges()) {
                double twice = 0.0;
                for (std::size_t i = 0; i < loop.size(); ++i) {
                    loop[i].z = z;
                    const auto& next = loop[(i + 1) % loop.size()];
                    twice += loop[i].x * next.y - next.x * loop[i].y;
                }
                const bool isHole = !face.outline.empty();
                if ((twice > 0.0) == (isFloor != isHole)) {
                    std::reverse(loop.begin(), loop.end());
                }
                face.outline.push_back(std::move(loop));
            }
            Fill(face, place, {lines}, room.area / static_cast<double>(count));
            room.faces.push_back(std::move(face));
        }
    }

    static std::pair<Behind, std::size_t> MostOf(const std::vector<Found>& column) {
        std::map<std::pair<Behind, std::size_t>, int> count;
        for (const auto& each : column) {
            ++count[each.Place()];
        }
        return std::max_element(count.begin(), count.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
    }

    void Fill(EnvelopeFace& face, const std::pair<Behind, std::size_t>& place, const std::vector<std::vector<Found>>& lines, double each) {
        face.behind = place.first;
        face.room = place.first == Behind::Room ? parts_[rooms_[place.second]].globalId : std::string();
        std::map<std::pair<std::vector<std::size_t>, int>, double> areas;
        double open = 0.0;
        for (const auto& column : lines) {
            for (const auto& line : column) {
                face.area += each;
                if (line.parts.empty()) {
                    open += each;
                } else {
                    areas[{line.parts, line.gaps}] += each * std::min(line.slant, 5.0);
                }
            }
        }
        face.isOpen = open > face.area * 0.5;
        for (const auto& [through, area] : areas) {
            face.patches.push_back(PatchOf(face, through.first, through.second, area));
        }
        if (open > 0.0 && !face.isOpen && face.behind == Behind::Outside) {
            notes_.insert("Some walls, floors or roofs around the rooms are missing.");
        }
    }

    EnvelopePatch PatchOf(const EnvelopeFace& face, const std::vector<std::size_t>& through, int gaps, double area) {
        EnvelopePatch patch;
        patch.area = area;
        const auto filling = std::find_if(through.begin(), through.end(), [&](std::size_t i) { return IsFilling(parts_[i].type); });
        patch.kind = parts_[filling == through.end() ? through.front() : *filling].type;
        for (const std::size_t i : through) {
            patch.parts.push_back(parts_[i].globalId);
        }
        if (filling != through.end()) {
            std::swap(patch.parts.front(), patch.parts[static_cast<std::size_t>(filling - through.begin())]);
            patch.u = FillingU(parts_[*filling]);
            return patch;
        }
        const double inside = face.side == EnvelopeFace::Side::Wall ? kInside : face.side == EnvelopeFace::Side::Floor ? 0.17 : 0.10;
        double resistance = inside + (face.behind == Behind::Room ? inside : face.behind == Behind::Ground ? 0.0 : kOutside) + gaps * kAirGap;
        for (const std::size_t i : through) {
            resistance += ResistanceOf(parts_[i]);
        }
        patch.u = 1.0 / resistance;
        return patch;
    }

    double FillingU(const IfcElement& part) {
        const double usual = part.type == IfcElementType::Door ? 1.8 : 1.3;
        const double known = GlassValue(building_, part, kTransmittance, 0.0);
        if (!(known > 0.0)) {
            notes_.insert(part.type == IfcElementType::Door ? "Doors without a U-value count with 1.8 W/(m² K)." : "Windows without a U-value count with 1.3 W/(m² K).");
        }
        return known > 0.0 ? known : usual;
    }

    double ResistanceOf(const IfcElement& part) {
        const auto type = building_.FindFamilyType(part.familyTypeId);
        if (type && !type->layers.empty()) {
            double sum = 0.0;
            for (const auto& layer : type->layers) {
                sum += layer.thickness / HeatThrough(layer.material);
            }
            return sum;
        }
        const auto form = part.form;
        const double thickness = type && type->defaultWidthOrThicknessM > 0.0 && HasLayers(part.type) ? type->defaultWidthOrThicknessM
                                 : part.type == IfcElementType::Wall                              ? PlanSizeOf(part).width
                                 : form                                                           ? form->height
                                                                                                  : part.bounds.SizeZ();
        return thickness / HeatThrough(part.materialName);
    }

    double HeatThrough(const std::string& material) {
        if (const auto known = ConductivityOf(material)) {
            return *known;
        }
        unknown_.insert(material.empty() ? "no material" : "\"" + material + "\"");
        return 1.0;
    }

    const IfcDocument& building_;
    const std::vector<IfcElement>& parts_;
    PartRays rays_;
    double ground_ = 0.0;
    std::vector<std::size_t> rooms_; // Places in the building
    std::vector<RoomSpace> spaces_;
    std::set<std::string> notes_;
    std::set<std::string> unknown_; // Materials
    std::vector<std::string> open_; // Rooms
    Envelopes out_;
};

} // namespace

double GlassValue(const IfcDocument& building, const IfcElement& part, const char* key, double usual) {
    const auto valueIn = [&](const std::map<std::string, std::string>& properties) {
        const auto found = properties.find(key);
        const double value = found == properties.end() ? 0.0 : NumberOr(found->second, 0.0);
        return value > 0.0 && value < 100.0 ? value : 0.0;
    };
    if (const double own = valueIn(part.properties); own > 0.0) {
        return own;
    }
    const auto type = building.FindFamilyType(part.familyTypeId);
    const double ofType = type ? valueIn(type->properties) : 0.0;
    return ofType > 0.0 ? ofType : usual;
}

Result<Envelopes> EnvelopesOf(const IfcDocument& building) {
    return EnvelopeFinder(building).Run();
}

} // namespace spark3d::bim
