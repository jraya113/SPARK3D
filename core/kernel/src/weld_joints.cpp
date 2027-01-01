#include "spark3d/kernel/weld_joints.hpp"

#include "occt_helpers.hpp"
#include "weld_seam.hpp"

#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace spark3d::kernel {

namespace {

using namespace weld;

WeldFaces AllFaces(const Shape& body) {
    WeldFaces out{body, std::vector<int>(static_cast<std::size_t>(SubShapes(UnwrapShape(body), TopAbs_FACE).Extent()))};
    std::iota(out.faces.begin(), out.faces.end(), 0);
    return out;
}

/// The seam that says most about a chain.
const Seam& LongestOf(const Chain& chain) {
    return *std::max_element(chain.seams.begin(), chain.seams.end(), [](const Seam& a, const Seam& b) { return a.Length() < b.Length(); });
}

class Finder {
public:
    Finder(const Shape& first, const Shape& second)
        : first_(first),
          second_(second),
          ones_(SubShapes(UnwrapShape(first), TopAbs_FACE)),
          twos_(SubShapes(UnwrapShape(second), TopAbs_FACE)) {}

    [[nodiscard]] WeldJoint JointOf(const Chain& chain, bool isButt) const {
        const Seam& seam = LongestOf(chain);
        WeldJoint out;
        out.firstFace = ones_.FindIndex(seam.first) - 1;
        out.secondFace = twos_.FindIndex(seam.second) - 1;
        out.isButt = isButt;
        out.isClosed = chain.isClosed;
        out.length = chain.Length();
        out.gap = seam.gap;
        const double one = ThicknessUnder(first_, seam.first).value_or(0.0);
        const double two = ThicknessUnder(second_, seam.second).value_or(0.0);
        out.thickness = one > 0.0 && two > 0.0 ? std::min(one, two) : std::max(one, two);
        return out;
    }

private:
    Shape first_;
    Shape second_;
    ShapeMap ones_;
    ShapeMap twos_;
};

/// Drops the rings inside of a longer one, as inside a tube.
void DropInner(std::vector<Chain>& chains) {
    double longest = 0.0;
    for (const auto& chain : chains) {
        longest = std::max(longest, chain.isClosed ? chain.Length() : 0.0);
    }
    std::erase_if(chains, [&](const Chain& chain) { return chain.isClosed && chain.Length() < longest - kTouch; });
}

/// Two plates have the same ring around the place where they meet as two bars. A weld goes along their widest side.
void OpenPlates(std::vector<Chain>& chains, bool isTube) {
    for (auto& chain : chains) {
        if (chain.isClosed && !isTube && chain.seams.size() > 1) {
            chain = Chain{{LongestOf(chain)}, false};
        }
    }
}

/// Whether the groove at `outer` goes through the wall as far as `inner`, on the other side of that wall.
bool ReachesThrough(const Shape& body, const Seam& outer, const Seam& inner) {
    const double at = outer.At(0.5 * outer.Length());
    const gp_Pnt here = outer.curve->Value(at);
    const gp_Pnt there = inner.curve->Value(inner.At(0.5 * inner.Length()));
    const auto up = NormalAt(outer.first, here);
    const auto down = NormalAt(inner.first, there);
    const auto thickness = ThicknessUnder(body, outer.first);
    if (!up || !down || !thickness || !up->IsOpposite(*down, 1.0e-3) || !outer.WayAt(at).IsParallel(inner.WayAt(inner.At(0.5 * inner.Length())), 1.0e-3)) {
        return false;
    }
    // At a miter, the inside of a side wall is moved along the wall as well.
    const gp_Vec way(here, there);
    return std::abs(-way.Dot(*up) - *thickness) < kTouch && way.Magnitude() < 2.0 * *thickness;
}

/// A groove takes the whole wall, so a seam on the other side of the same wall is no second joint.
void DropBacks(std::vector<Chain>& chains, const Shape& first) {
    std::stable_sort(chains.begin(), chains.end(), [](const Chain& a, const Chain& b) { return a.Length() > b.Length() + kTouch; });
    std::vector<Chain> kept;
    for (auto& chain : chains) {
        const bool isBack = !chain.isClosed && std::any_of(kept.begin(), kept.end(), [&](const Chain& other) {
            return !other.isClosed && ReachesThrough(first, LongestOf(other), LongestOf(chain));
        });
        if (!isBack) {
            kept.push_back(std::move(chain));
        }
    }
    chains = std::move(kept);
}

} // namespace

Result<std::vector<WeldJoint>> FindWeldJoints(const Shape& first, const Shape& second, double mostGap, double least) {
    using Out = Result<std::vector<WeldJoint>>;
    if (first.IsNull() || second.IsNull()) {
        return Out::Failure("There is nothing to weld");
    }
    return Guarded("The joints could not be found", [&]() -> Out {
        const Finder finder(first, second);
        const WeldFaces ones = AllFaces(first);
        const WeldFaces twos = AllFaces(second);
        std::vector<WeldJoint> out;
        FilletBead corner;
        corner.mostGap = mostGap;
        auto corners = FindCorners(ones, twos, corner);
        if (corners) {
            DropInner(corners.value.chains);
            for (const auto& chain : corners.value.chains) {
                out.push_back(finder.JointOf(chain, false));
            }
        }
        auto butts = FindButts(ones, twos, mostGap, false);
        if (butts) {
            const auto rings = std::count_if(butts.value.chains.begin(), butts.value.chains.end(), [](const Chain& chain) { return chain.isClosed; });
            DropInner(butts.value.chains);
            OpenPlates(butts.value.chains, rings > 1);
            DropBacks(butts.value.chains, first);
            for (const auto& chain : butts.value.chains) {
                out.push_back(finder.JointOf(chain, true));
            }
        }
        std::erase_if(out, [&](const WeldJoint& joint) { return joint.length < least; });
        return Out::Success(std::move(out));
    });
}

} // namespace spark3d::kernel
