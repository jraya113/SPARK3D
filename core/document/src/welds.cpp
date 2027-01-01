#include "spark3d/document/welds.hpp"

#include "feature_support.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/weld_joints.hpp"
#include "weld_features.hpp"

#include <iterator>
#include <map>
#include <algorithm>
#include <cmath>
#include <list>
#include <mutex>

namespace spark3d::document {

namespace {

using namespace support;
using kernel::WeldFaces;
using kernel::WeldJoint;

kernel::Result<WeldFaces> FacesNow(const ICommandSession& session, const std::string& bodyId, const std::vector<std::string>& faceIds) {
    using Out = kernel::Result<WeldFaces>;
    auto body = session.GetBodyShape(bodyId);
    if (!body) {
        return Out::Failure(BodyMissing(bodyId));
    }
    WeldFaces out{std::move(body.value), {}};
    for (const auto& id : faceIds) {
        const auto index = session.ResolveFaceIndex(bodyId, id);
        if (!index) {
            return Out::Failure(FaceMissing(id));
        }
        out.faces.push_back(*index);
    }
    return Out::Success(std::move(out));
}

bool AreNear(const kernel::BoundingBox& a, const kernel::BoundingBox& b, double gap) {
    return a.min.x <= b.max.x + gap && b.min.x <= a.max.x + gap && a.min.y <= b.max.y + gap && b.min.y <= a.max.y + gap &&
           a.min.z <= b.max.z + gap && b.min.z <= a.max.z + gap;
}

/// Two bodies that could be welded, with their faces in the order of the kernel.
struct Pair {
    std::string first;
    std::string second;
    std::vector<FaceRef> ones;
    std::vector<FaceRef> twos;
};

std::string FaceId(const std::vector<FaceRef>& faces, int index) {
    const auto found = std::find_if(faces.begin(), faces.end(), [&](const FaceRef& face) { return face.currentIndex == index; });
    return found == faces.end() ? std::string() : found->id;
}

FeatureNode WeldFor(const Pair& pair, const WeldJoint& joint, const WeldRule& rule) {
    FeatureNode f;
    f.type = FeatureType::Weld;
    f.name = "Weld";
    f.text = rule.filler;
    f.targetBodyId = pair.first;
    f.targetFaceIds = {FaceId(pair.ones, joint.firstFace)};
    f.toolBodyId = pair.second;
    f.toolFaceId = FaceId(pair.twos, joint.secondFace);
    auto& p = f.parameters;
    p[param::kAllAround] = joint.isClosed ? 1.0 : 0.0;
    p[param::kMostGap] = rule.mostGap;
    const auto rounded = [](double value) { return std::max(1.0, std::round(value)); };
    if (!joint.isButt) {
        const double leg = joint.thickness > 0.0 ? rule.legShare * joint.thickness : 0.5 * (rule.leastLeg + rule.mostLeg);
        p[param::kKind] = static_cast<double>(WeldKind::Fillet);
        p[param::kLeg] = rounded(std::clamp(leg, rule.leastLeg, rule.mostLeg));
        return f;
    }
    if (joint.thickness <= rule.plainUpTo) {
        p[param::kKind] = static_cast<double>(WeldKind::Square);
        p[param::kRootGap] = std::max(joint.gap, 0.5 * joint.thickness);
        return f;
    }
    p[param::kKind] = static_cast<double>(WeldKind::V);
    p[param::kAngleDeg] = 60.0;
    p[param::kRootGap] = std::max(joint.gap, 2.0);
    p[param::kRootFace] = std::min(2.0, 0.25 * joint.thickness);
    p[param::kBothSides] = joint.thickness >= rule.bothSidesFrom && !joint.isClosed ? 1.0 : 0.0;
    return f;
}

kernel::Result<WeldFacts> WorkOut(const ICommandSession& session, const FeatureNode& weld) {
    using Out = kernel::Result<WeldFacts>;
    WeldFacts facts;
    facts.featureId = weld.id;
    facts.kind = static_cast<WeldKind>(GetInt(weld, param::kKind, 0));
    facts.filler = weld.text;
    const auto sketch = session.GetFeature(weld.referenceFeatureId);
    // In the document, spots and seams have taken their place out of the parts already.
    if (!weld.id.empty() && !TakesFiller(facts.kind)) {
        const auto body = session.GetBodyShape(weld.outputBodyId);
        if (!body) {
            return Out::Failure(body.error);
        }
        facts.volume = Volume(body.value);
        facts.pieces = SolidCount(body.value);
        if (facts.kind == WeldKind::Seam && sketch && sketch->sketch) {
            for (const auto& line : ProfileOf(*sketch->sketch)) {
                facts.length += std::hypot(line.points.back().u - line.points.front().u, line.points.back().v - line.points.front().v);
            }
        }
        return Out::Success(std::move(facts));
    }
    const auto first = FacesNow(session, weld.targetBodyId, weld.targetFaceIds);
    if (!first) {
        return Out::Failure(first.error);
    }
    WeldFaces second;
    if (!weld.toolBodyId.empty()) {
        const auto found = FacesNow(session, weld.toolBodyId, weld.toolFaceId.empty() ? std::vector<std::string>() : std::vector{weld.toolFaceId});
        if (!found) {
            return Out::Failure(found.error);
        }
        second = found.value;
    }
    const auto made = MakeWeld(weld, first.value, second, sketch ? &*sketch : nullptr);
    if (!made) {
        return Out::Failure(made.error);
    }
    const auto& bead = made.value.bead;
    // A groove that this weld has cut is there when one looks again, and so are the changes of later steps.
    const auto body = weld.id.empty() ? kernel::Result<Shape>::Success(bead.shape) : session.GetBodyShape(weld.outputBodyId);
    const Shape& shape = body ? body.value : bead.shape;
    facts.length = bead.length;
    facts.gap = bead.gap;
    facts.isClosed = bead.isClosed;
    facts.standsOver = bead.standsOver;
    facts.middle = bead.middle;
    facts.sections = bead.sections;
    facts.thickness = made.value.thickness;
    facts.wasPrepared = made.value.wasPrepared;
    facts.volume = Volume(shape);
    facts.pieces = SolidCount(shape);
    return Out::Success(std::move(facts));
}

/// The facts of welds whose parts have not changed since. Symbols and lists ask for them after each change of the document.
class KnownWelds {
public:
    kernel::Result<WeldFacts> Of(const ICommandSession& session, const FeatureNode& weld) {
        Entry wanted{weld, {}, kernel::Result<WeldFacts>::Failure("")};
        for (const auto& id : {weld.targetBodyId, weld.toolBodyId, weld.outputBodyId}) {
            auto shape = id.empty() ? kernel::Result<Shape>::Failure("") : session.GetBodyShape(id);
            wanted.shapes.push_back(shape ? std::move(shape.value) : Shape());
        }
        {
            const std::lock_guard lock(guard_);
            const auto found = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.IsFor(wanted); });
            if (found != entries_.end()) {
                return found->facts;
            }
        }
        wanted.facts = WorkOut(session, weld);
        const std::lock_guard lock(guard_);
        entries_.push_front(wanted);
        if (entries_.size() > kMost) {
            entries_.pop_back();
        }
        return wanted.facts;
    }

private:
    static constexpr std::size_t kMost = 500;
    struct Entry {
        FeatureNode weld;
        std::vector<Shape> shapes; // Kept, so that no other shape gets their place in memory
        kernel::Result<WeldFacts> facts;

        [[nodiscard]] bool IsFor(const Entry& other) const {
            return weld == other.weld && std::equal(shapes.begin(), shapes.end(), other.shapes.begin(), other.shapes.end(), [](const Shape& a, const Shape& b) {
                       return a.IsNull() ? b.IsNull() : !b.IsNull() && kernel::OcctShape(a).IsSame(kernel::OcctShape(b));
                   });
        }
    };
    std::mutex guard_;
    std::list<Entry> entries_;
};

bool IsGroove(const FeatureNode& weld) {
    const int kind = GetInt(weld, param::kKind, 0);
    return kind >= static_cast<int>(WeldKind::Square) && kind <= static_cast<int>(WeldKind::J);
}

bool IsWelded(const std::vector<FeatureNode>& features, const FeatureNode& weld) {
    return std::any_of(features.begin(), features.end(), [&](const FeatureNode& f) {
        if (f.type != FeatureType::Weld || !IsActive(f)) {
            return false;
        }
        const bool isSame = f.targetBodyId == weld.targetBodyId && f.toolBodyId == weld.toolBodyId;
        const bool isTurned = f.targetBodyId == weld.toolBodyId && f.toolBodyId == weld.targetBodyId;
        if (!isSame && !isTurned) {
            return false;
        }
        if (IsGroove(f) && IsGroove(weld)) {
            return true; // From the other side it is the same joint
        }
        const auto has = [&](const std::string& id) { return f.toolFaceId == id || std::find(f.targetFaceIds.begin(), f.targetFaceIds.end(), id) != f.targetFaceIds.end(); };
        return GetInt(f, param::kAllAround, 0) != 0 || GetInt(f, param::kBothSides, 0) != 0 || (has(weld.targetFaceIds.front()) && has(weld.toolFaceId));
    });
}

/// A wall from edge to edge of its plate has a corner on each side. One weld with both sides takes their place.
std::vector<FeatureNode> JoinSides(const ICommandSession& session, std::vector<FeatureNode> welds) {
    std::vector<FeatureNode> out;
    while (!welds.empty()) {
        FeatureNode weld = std::move(welds.front());
        welds.erase(welds.begin());
        const bool isOpenFillet = GetInt(weld, param::kKind, 0) == 0 && GetInt(weld, param::kAllAround, 0) == 0;
        for (auto it = welds.begin(); isOpenFillet && it != welds.end(); ++it) {
            if (GetInt(*it, param::kKind, 0) != 0 || GetInt(*it, param::kAllAround, 0) != 0) {
                continue;
            }
            FeatureNode both = weld;
            both.parameters[param::kBothSides] = 1.0;
            const auto one = DescribeWeld(session, weld);
            const auto two = DescribeWeld(session, *it);
            const auto together = DescribeWeld(session, both);
            if (one && two && together && std::abs(one.value.length + two.value.length - together.value.length) < 1.0e-3) {
                weld = std::move(both);
                welds.erase(it);
                break;
            }
        }
        out.push_back(std::move(weld));
    }
    return out;
}

} // namespace

bool TakesFiller(WeldKind kind) {
    return kind != WeldKind::Spot && kind != WeldKind::Seam;
}

std::optional<FeatureNode> WeldOf(const ICommandSession& session, std::string_view bodyId) {
    for (auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::Weld && f.outputBodyId == bodyId) {
            return std::move(f);
        }
    }
    return std::nullopt;
}

kernel::Result<WeldFacts> DescribeWeld(const ICommandSession& session, const FeatureNode& weld) {
    if (weld.id.empty()) {
        return WorkOut(session, weld);
    }
    static KnownWelds known;
    return known.Of(session, weld);
}

std::vector<std::string> JoinedBodies(const FeatureNode& weld) {
    std::vector<std::string> out{weld.targetBodyId};
    if (!weld.toolBodyId.empty() && weld.toolBodyId != weld.targetBodyId) {
        out.push_back(weld.toolBodyId);
    }
    return out;
}

std::vector<std::string> WeldsBetween(const ICommandSession& session, const std::vector<std::string>& bodyIds) {
    std::vector<std::string> out;
    for (const auto& f : session.ListFeatures()) {
        if (f.type != FeatureType::Weld || !session.GetBodyShape(f.outputBodyId)) {
            continue;
        }
        const auto joined = JoinedBodies(f);
        if (std::ranges::all_of(joined, [&](const auto& id) { return std::ranges::find(bodyIds, id) != bodyIds.end(); })) {
            out.push_back(f.outputBodyId);
        }
    }
    return out;
}

int LeaveOutMeetingWelds(assembly::ClearanceReport& report, const ICommandSession& session) {
    constexpr double kMostShare = 0.2; // Of the smaller weld
    std::map<std::string, double> volumes;
    for (const auto& f : session.ListFeatures()) {
        const auto volume = f.type == FeatureType::Weld ? session.GetBodyVolume(f.outputBodyId) : kernel::Result<double>::Failure("");
        if (volume) {
            volumes[f.outputBodyId] = volume.value;
        }
    }
    return static_cast<int>(std::erase_if(report.pairs, [&](const assembly::PairCheck& pair) {
        const auto a = volumes.find(pair.a);
        const auto b = volumes.find(pair.b);
        return a != volumes.end() && b != volumes.end() && pair.state == assembly::PairState::Overlap && pair.volume > 0.0 &&
               pair.volume < kMostShare * std::min(a->second, b->second);
    }));
}

kernel::Result<std::vector<FeatureNode>> ProposeWelds(const ICommandSession& session, const std::vector<std::string>& bodyIds, const WeldRule& rule) {
    using Out = kernel::Result<std::vector<FeatureNode>>;
    const auto features = session.ListFeatures();
    std::vector<FeatureNode> out;
    for (std::size_t i = 0; i < bodyIds.size(); ++i) {
        const auto one = session.GetBodyShape(bodyIds[i]);
        const auto oneBox = session.GetBodyBoundingBox(bodyIds[i]);
        for (std::size_t k = i + 1; one && oneBox && k < bodyIds.size(); ++k) {
            const auto twoBox = session.GetBodyBoundingBox(bodyIds[k]);
            if (!twoBox || !AreNear(oneBox.value, twoBox.value, rule.mostGap)) {
                continue;
            }
            const auto two = session.GetBodyShape(bodyIds[k]);
            const auto joints = two ? kernel::FindWeldJoints(one.value, two.value, rule.mostGap, rule.least) : kernel::Result<std::vector<WeldJoint>>::Failure(two.error);
            if (!joints) {
                return Out::Failure(joints.error);
            }
            const Pair pair{bodyIds[i], bodyIds[k], session.ListFaces(bodyIds[i]), session.ListFaces(bodyIds[k])};
            std::vector<FeatureNode> own;
            for (const auto& joint : joints.value) {
                FeatureNode weld = WeldFor(pair, joint, rule);
                // A joint that the kernel cannot weld is no help in the list.
                if (!IsWelded(features, weld) && DescribeWeld(session, weld)) {
                    own.push_back(std::move(weld));
                }
            }
            own = JoinSides(session, std::move(own));
            std::move(own.begin(), own.end(), std::back_inserter(out));
        }
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::document
