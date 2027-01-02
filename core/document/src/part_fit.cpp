#include "spark3d/document/part_fit.hpp"

#include "feature_support.hpp"
#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/related_items.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

namespace spark3d::document {

using namespace support;
using assembly::ConstraintKind;
using kernel::BoundingBox;

namespace {

constexpr double kClose = 0.01; // Faces and axes that lie on each other
constexpr double kStraight = 1.0e-5;

/// A round face: a hole, or a pin.
struct Round {
    std::string id;
    Vec3 from{};
    Vec3 to{};
    Vec3 way{};
    double radius = 0.0;
    bool isHole = false;
    std::vector<std::pair<Vec3, Vec3>> seats{}; // Flat faces at its ends: a point, and the way out of the body
};

struct Part {
    std::string id;
    std::string component; // The feature. Empty for a body that was modeled here
    Shape shape;
    BoundingBox bounds{};
    std::vector<FaceRef> faces;
    std::vector<Round> rounds;
};

bool Overlap(const BoundingBox& a, const BoundingBox& b, double room) {
    return a.min.x <= b.max.x + room && b.min.x <= a.max.x + room && a.min.y <= b.max.y + room && b.min.y <= a.max.y + room &&
           a.min.z <= b.max.z + room && b.min.z <= a.max.z + room;
}

/// How far a point is from the line through `at` along `way`.
double OffLine(const Vec3& point, const Vec3& at, const Vec3& way) {
    const Vec3 off = point - at;
    return Length(off - way * Dot(off, way));
}

std::vector<Round> RoundsOf(const Part& part) {
    std::vector<Round> out;
    for (const auto& face : part.faces) {
        if (face.info.surfaceType != kernel::FaceSurfaceType::Cylinder) {
            continue;
        }
        const auto wall = kernel::DescribeCylinderFace(part.shape, face.currentIndex);
        if (!wall || face.info.area < 0.45 * 2.0 * std::numbers::pi * wall.value.radius * wall.value.length) {
            continue; // Less than half around is a rounded corner.
        }
        Round round;
        round.id = face.id;
        round.way = UnitOr(wall.value.axis.direction, {0, 0, 1});
        round.from = wall.value.axis.origin;
        round.to = round.from + round.way * wall.value.length;
        round.radius = wall.value.radius;
        round.isHole = kernel::IsHoleWall(part.shape, face.currentIndex);
        const bool isKnown = std::any_of(out.begin(), out.end(), [&](const Round& other) {
            return std::abs(other.radius - round.radius) < kClose && OffLine(round.from, other.from, other.way) < kClose &&
                   std::min(Length(round.from - other.from), Length(round.from - other.to)) < kClose;
        });
        if (isKnown) {
            continue; // The other half of the same wall
        }
        for (const int beside : kernel::NeighborFaces(part.shape, face.currentIndex)) {
            const auto flat = std::find_if(part.faces.begin(), part.faces.end(), [&](const auto& f) { return f.currentIndex == beside; });
            if (flat != part.faces.end() && flat->info.surfaceType == kernel::FaceSurfaceType::Plane &&
                std::abs(Dot(flat->info.normal, round.way)) > 1.0 - kStraight) {
                round.seats.push_back({round.from + round.way * Dot(flat->info.centroid - round.from, round.way), flat->info.normal});
            }
        }
        out.push_back(std::move(round));
    }
    return out;
}

std::vector<Part> PartsOf(const ICommandSession& session) {
    std::vector<Part> out;
    const auto features = session.ListFeatures();
    for (const auto& body : session.ListBodies()) {
        const auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            continue;
        }
        const auto placed = ComponentOfBody(features, body.id);
        Part part{body.id, placed.component && !placed.pattern ? placed.component->id : std::string(), shape.value, body.bounds,
                  session.ListFaces(body.id), {}};
        part.rounds = RoundsOf(part);
        out.push_back(std::move(part));
    }
    return out;
}

struct Idea {
    FeatureNode constraint;
    int order = 0;     // Axes first, then faces on each other, then level ones
    double size = 0.0; // The larger the contact, the better it says how a part is meant to sit
};

FeatureNode Constraint(ConstraintKind kind, const Part& moving, const std::string& face, const Part& other, const std::string& otherFace) {
    FeatureNode f;
    f.type = FeatureType::Constraint;
    f.name = kind == ConstraintKind::Flush ? "Flush" : "Mate";
    f.toolBodyId = moving.id;
    f.toolFaceId = face;
    f.targetBodyId = other.id;
    f.targetFaceId = otherFace;
    f.parameters = {{param::kKind, static_cast<double>(kind)}, {param::kOffset, 0.0}};
    return f;
}

void CollectBetween(const Part& a, const Part& b, std::vector<Idea>& ideas) {
    if (!Overlap(a.bounds, b.bounds, kClose)) {
        return;
    }
    for (const auto& one : a.rounds) {
        for (const auto& two : b.rounds) {
            if (std::abs(Dot(one.way, two.way)) < 1.0 - kStraight || OffLine(one.from, two.from, two.way) > kClose) {
                continue;
            }
            // They share a stretch of the axis, or end at the same place.
            const double low = Dot(two.from - one.from, one.way);
            const double high = Dot(two.to - one.from, one.way);
            const double shared = std::min(Length(one.to - one.from), std::max(low, high)) - std::max(0.0, std::min(low, high));
            const bool isPin = one.isHole != two.isHole;
            const double play = isPin ? std::abs(one.radius - two.radius) : 0.0;
            if (shared < -kClose || (isPin && play > 0.15 * std::max(one.radius, two.radius) + 0.1) || (!one.isHole && !two.isHole)) {
                continue;
            }
            ideas.push_back({Constraint(ConstraintKind::Mate, a, one.id, b, two.id), 0, std::min(one.radius, two.radius) + std::max(shared, 0.0)});
        }
    }
    for (const auto& one : a.faces) {
        if (one.info.surfaceType != kernel::FaceSurfaceType::Plane) {
            continue;
        }
        for (const auto& two : b.faces) {
            if (two.info.surfaceType != kernel::FaceSurfaceType::Plane) {
                continue;
            }
            const double same = Dot(one.info.normal, two.info.normal);
            if (std::abs(same) < 1.0 - kStraight || std::abs(Dot(two.info.centroid - one.info.centroid, one.info.normal)) > kClose) {
                continue;
            }
            const double size = std::min(one.info.area, two.info.area);
            if (same < 0.0) {
                if (Overlap(one.info.bounds, two.info.bounds, kClose)) {
                    ideas.push_back({Constraint(ConstraintKind::Mate, a, one.id, b, two.id), 1, size});
                }
            } else {
                ideas.push_back({Constraint(ConstraintKind::Flush, a, one.id, b, two.id), 2, size});
            }
        }
    }
}

int FreedomOf(const ICommandSession& session) {
    int out = 0;
    for (const auto& [part, freedom] : session.GetAssemblyState().freedom) {
        out += freedom;
    }
    return out;
}

/// A move of the whole part.
struct Motion {
    Plane3 frame{}; // As from MotionBetween
    [[nodiscard]] Vec3 Of(const Vec3& point) const { return PointIn(frame, point); }
    [[nodiscard]] Vec3 Turned(const Vec3& way) const { return Of(way) - Of({}); }
};

/// Brings the line of `a` to that of `b`, and with `side` a direction square to it.
Plane3 FrameOn(const Vec3& at, const Vec3& way, const Vec3& side) {
    const Vec3 across = side - way * Dot(side, way);
    return {at, way, Length(across) > 1.0e-6 ? UnitOr(across, {1, 0, 0}) : AnyPerpendicular(way)};
}

bool CanMatch(const Round& moving, const Round& other) {
    if (!moving.isHole && !other.isHole) {
        return false;
    }
    if (moving.isHole && other.isHole) {
        return std::abs(moving.radius - other.radius) < 0.35 * std::max(moving.radius, other.radius);
    }
    const double play = moving.isHole ? moving.radius - other.radius : other.radius - moving.radius;
    return play > -kClose && play < 0.15 * std::max(moving.radius, other.radius) + 0.3;
}

} // namespace

std::vector<FeatureNode> SuggestConstraints(const ICommandSession& session, const std::string& bodyId, int most) {
    const auto parts = PartsOf(session);
    std::vector<Idea> ideas;
    for (std::size_t a = 0; a < parts.size(); ++a) {
        for (std::size_t b = a + 1; b < parts.size(); ++b) {
            if ((parts[a].component.empty() && parts[b].component.empty()) || parts[a].component == parts[b].component ||
                (!bodyId.empty() && parts[a].id != bodyId && parts[b].id != bodyId)) {
                continue;
            }
            // The part that came later goes to the other one.
            CollectBetween(parts[b], parts[a], ideas);
        }
    }
    std::stable_sort(ideas.begin(), ideas.end(), [](const Idea& a, const Idea& b) {
        return a.order != b.order ? a.order < b.order : a.size > b.size;
    });

    // A copy of the assembly tells whether each one still takes away some freedom.
    std::vector<FeatureNode> out;
    const auto copy = session.Copy();
    int freedom = FreedomOf(*copy);
    std::map<std::pair<std::string, std::string>, int> idle; // Between two parts, in a row
    for (const auto& idea : ideas) {
        auto& waste = idle[{idea.constraint.toolBodyId, idea.constraint.targetBodyId}];
        if (freedom == 0 || static_cast<int>(out.size()) >= most || waste > 12) {
            continue;
        }
        if (!copy->AddFeature(idea.constraint).ok) {
            ++waste;
            continue;
        }
        if (const int left = FreedomOf(*copy); left < freedom) {
            freedom = left;
            waste = 0;
            out.push_back(idea.constraint);
        } else {
            (void)copy->Undo();
            ++waste;
        }
    }
    return out;
}

namespace {

/// Finds places where a part fits beside others
class PlaceFinding {
public:
    PlaceFinding(const ICommandSession& session, const std::string& bodyId, int most) : session_(session), bodyId_(bodyId), most_(most) {}

    std::vector<FittingPlace> Run();

private:
    struct Try {
        Motion motion;
        int matches = 0;
        double held = 0.0; // How much of the axes is shared
        double way = 0.0;  // How far the part goes
    };

    void Judge(const Motion& motion, const Part& other);
    void Put(const Round& mine, const Vec3& mySide, const Round& theirs, const Vec3& theirSide, const Part& other);
    void CollectTries();
    void CheckTries();

    const ICommandSession& session_;
    const std::string& bodyId_;
    int most_;
    PlacedPart placed_;
    std::vector<Part> parts_;
    Part moving_;
    std::vector<Try> tries_;
    Vec3 middle_;
    std::size_t kMostTries_ = 3000;
    std::vector<FittingPlace> out_;
    int checks_ = 0;
};

std::vector<FittingPlace> PlaceFinding::Run() {
    const auto features = session_.ListFeatures();
    placed_ = ComponentOfBody(features, bodyId_);
    parts_ = PartsOf(session_);
    const auto own = std::find_if(parts_.begin(), parts_.end(), [&](const Part& p) { return p.id == bodyId_; });
    if (own == parts_.end() || !placed_.component || placed_.pattern) {
        return {};
    }
    moving_ = *own;
    parts_.erase(own);

    middle_ = (moving_.bounds.min + moving_.bounds.max) * 0.5;
    // Two holes with the same distance fix how a part is turned. With one, it keeps its turn as far as it goes.
    CollectTries();
    CheckTries();
    return out_;
}

void PlaceFinding::Judge(const Motion& motion, const Part& other) {
    Try out{motion, 0, 0.0, Length(motion.Of(middle_) - middle_)};
    for (const auto& mine : moving_.rounds) {
        const Vec3 at = motion.Of(mine.from);
        const Vec3 end = motion.Of(mine.to);
        const Vec3 way = motion.Turned(mine.way);
        for (const auto& theirs : other.rounds) {
            if (!CanMatch(mine, theirs) || std::abs(Dot(way, theirs.way)) < 1.0 - 1.0e-4 || OffLine(at, theirs.from, theirs.way) > 0.1) {
                continue;
            }
            const double a = Dot(at - theirs.from, theirs.way);
            const double b = Dot(end - theirs.from, theirs.way);
            const double shared = std::min(Length(theirs.to - theirs.from), std::max(a, b)) - std::max(0.0, std::min(a, b));
            if (shared > -0.05) {
                ++out.matches;
                out.held += std::max(shared, 0.0);
                break;
            }
        }
    }
    const bool isKnown = std::any_of(tries_.begin(), tries_.end(), [&](const Try& known) {
        return Length(known.motion.Of(moving_.bounds.min) - motion.Of(moving_.bounds.min)) < 0.01 &&
               Length(known.motion.Of(moving_.bounds.max) - motion.Of(moving_.bounds.max)) < 0.01 &&
               Length(known.motion.Of({}) - motion.Of({})) < 0.01;
    });
    if (out.matches > 0 && !isKnown) {
        tries_.push_back(out);
    }
}

void PlaceFinding::Put(const Round& mine, const Vec3& mySide, const Round& theirs, const Vec3& theirSide, const Part& other) {
    for (const double sense : {1.0, -1.0}) {
        const Vec3 way = theirs.way * (Dot(mine.way, theirs.way) < 0.0 ? -sense : sense);
        const Motion turned{MotionBetween(FrameOn(mine.from, mine.way, mySide), FrameOn(theirs.from, way, theirSide))};
        for (const auto& [at, out] : mine.seats) {
            for (const auto& [seat, normal] : theirs.seats) {
                if (tries_.size() < kMostTries_ && Dot(turned.Turned(out), normal) < -0.999) {
                    Motion motion = turned;
                    motion.frame.origin = motion.frame.origin + theirs.way * Dot(seat - turned.Of(at), theirs.way);
                    Judge(motion, other);
                }
            }
        }
    }
}

void PlaceFinding::CollectTries() {
    for (const auto& other : parts_) {
        const auto pairs = [](const Part& part, const auto& use) {
            for (std::size_t i = 0; i < part.rounds.size(); ++i) {
                for (std::size_t j = 0; j < part.rounds.size(); ++j) {
                    const auto& a = part.rounds[i];
                    const auto& b = part.rounds[j];
                    const Vec3 off = b.from - a.from;
                    const Vec3 across = off - a.way * Dot(off, a.way);
                    if (i != j && std::abs(Dot(a.way, b.way)) > 1.0 - kStraight && Length(across) > 0.5) {
                        use(a, b, across);
                    }
                }
            }
        };
        const std::size_t before = tries_.size();
        pairs(moving_, [&](const Round& a, const Round& b, const Vec3& across) {
            pairs(other, [&](const Round& c, const Round& d, const Vec3& across2) {
                if (tries_.size() < kMostTries_ && CanMatch(a, c) && CanMatch(b, d) && std::abs(Length(across) - Length(across2)) < 0.1) {
                    Put(a, across, c, across2, other);
                }
            });
        });
        if (tries_.size() == before) {
            for (const auto& mine : moving_.rounds) {
                for (const auto& theirs : other.rounds) {
                    if (CanMatch(mine, theirs)) {
                        const Vec3 side = AnyPerpendicular(theirs.way);
                        Put(mine, std::abs(Dot(mine.way, theirs.way)) > 0.999 ? side : AnyPerpendicular(mine.way), theirs, side, other);
                    }
                }
            }
        }
    }
    std::stable_sort(tries_.begin(), tries_.end(), [](const Try& a, const Try& b) {
        if (a.matches != b.matches) {
            return a.matches > b.matches;
        }
        return std::abs(a.held - b.held) > 0.01 ? a.held > b.held : a.way < b.way;
    });
}

void PlaceFinding::CheckTries() {
    for (const auto& each : tries_) {
        if (static_cast<int>(out_.size()) >= most_ || ++checks_ > 60) {
            break;
        }
        const auto shape = kernel::PlaceOnFrame(moving_.shape, each.motion.frame);
        const auto box = shape ? KernelAdapter::ComputeBoundingBox(shape.value) : kernel::Result<BoundingBox>::Failure(shape.error);
        if (!box) {
            continue;
        }
        const double limit = 1.0e-4 * std::max(1.0, Volume(moving_.shape));
        const bool isBlocked = std::any_of(parts_.begin(), parts_.end(), [&](const Part& other) {
            if (!Overlap(box.value, other.bounds, -kClose)) {
                return false;
            }
            const auto shared = KernelAdapter::Boolean(other.shape, shape.value, kernel::BooleanOp::Common);
            return shared && Volume(shared.value) > limit;
        });
        if (isBlocked) {
            continue;
        }
        const Plane3& now = placed_.component->plane;
        out_.push_back({{placed_.component->id, bodyId_, {each.motion.Of(now.origin), each.motion.Turned(now.normal), each.motion.Turned(now.xDir)}},
                        each.matches});
    }
}

} // namespace

std::vector<FittingPlace> FindFittingPlaces(const ICommandSession& session, const std::string& bodyId, int most) {
    return PlaceFinding(session, bodyId, most).Run();
}

} // namespace spark3d::document
