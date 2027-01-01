#include "spark3d/mbd/weld_symbols.hpp"

#include "math.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/mbd/welds.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>

namespace spark3d::mbd {

using document::FeatureNode;
using document::FeatureType;
using drawing::Weld;
using drawing::WeldKind;
using drawing::WeldSign;
namespace param = document::param;

namespace {

static_assert(static_cast<int>(WeldKind::Edge) == static_cast<int>(document::WeldKind::Edge), "Both lists have the same order");

double ValueOf(const FeatureNode& f, const char* name, double fallback = 0.0) {
    const auto found = f.parameters.find(name);
    return found == f.parameters.end() ? fallback : found->second;
}

std::string Text(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::round(value * 1000.0) / 1000.0;
    return out.str();
}

/// The first number of a text, such as 60 in "60°".
double NumberIn(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double value = 0.0;
    return in >> value ? value : 0.0;
}

bool IsGroove(WeldKind kind) {
    return kind >= WeldKind::Square && kind <= WeldKind::J;
}

std::string SizeOf(const FeatureNode& f, WeldKind kind, double unit) {
    const auto size = [&](const char* name) { return Text(ValueOf(f, name) / unit); };
    if (kind == WeldKind::Fillet) {
        if (ValueOf(f, param::kThroat) != 0.0) {
            return "a" + size(param::kLeg);
        }
        const double second = ValueOf(f, param::kLeg2);
        return size(param::kLeg) + (second > 0.0 && second != ValueOf(f, param::kLeg) ? "x" + size(param::kLeg2) : "");
    }
    if (kind == WeldKind::Spot || kind == WeldKind::Seam || kind == WeldKind::Back || kind == WeldKind::Edge) {
        return size(param::kWidth);
    }
    if (kind == WeldKind::Surfacing) {
        return size(param::kThickness);
    }
    return ValueOf(f, param::kDepth) > 0.0 ? size(param::kDepth) : std::string();
}

std::string LengthOf(const FeatureNode& f, double unit) {
    const double each = ValueOf(f, param::kPieceLength);
    const double pitch = ValueOf(f, param::kPitch);
    const auto count = static_cast<int>(ValueOf(f, param::kCount));
    if (each <= 0.0) {
        return {};
    }
    if (count > 0 && pitch > each) {
        return std::to_string(count) + "x" + Text(each / unit) + " (" + Text((pitch - each) / unit) + ")";
    }
    return Text(each / unit) + (pitch > each ? "-" + Text(pitch / unit) : "");
}

/// The symbol follows the weld, and keeps its place.
void Follow(Annotation& item, const FeatureNode& weld, const document::ICommandSession& session, double unit) {
    auto sign = SignOf(weld, unit);
    item.on.clear();
    if (!weld.targetFaceIds.empty()) {
        item.on.push_back({weld.targetBodyId, weld.targetFaceIds.front()});
    }
    if (!weld.toolFaceId.empty()) {
        item.on.push_back({weld.toolBodyId, weld.toolFaceId});
    }
    drawing::ModelWeld made;
    made.body = weld.outputBodyId;
    if (const auto facts = document::DescribeWeld(session, weld)) {
        made.length = facts.value.length;
        made.volume = facts.value.volume;
        if (IsGroove(sign.arrow->kind)) {
            made.middle = facts.value.middle; // The faces end beside the bead. Other welds lie at their faces.
        }
        if (sign.arrow->kind == WeldKind::Spot) {
            sign.arrow->length = "(" + std::to_string(facts.value.pieces) + ")";
        }
    } else {
        made.problem = facts.error;
    }
    item.content = drawing::Sign(std::move(sign));
    item.solid = std::move(made);
}

} // namespace

Weld SignOf(const FeatureNode& weld, double unit) {
    Weld out;
    WeldSign side;
    side.kind = static_cast<WeldKind>(std::clamp(static_cast<int>(ValueOf(weld, param::kKind)), 0, static_cast<int>(WeldKind::Edge)));
    side.size = SizeOf(weld, side.kind, unit);
    side.length = LengthOf(weld, unit);
    if (IsGroove(side.kind)) {
        side.root = Text(ValueOf(weld, param::kRootGap, 2.0) / unit);
        side.angle = side.kind == WeldKind::Square ? std::string() : Text(ValueOf(weld, param::kAngleDeg, 60.0)) + "\u00b0";
    }
    const double bulge = ValueOf(weld, param::kBulge);
    side.contour = bulge > 0.0 ? drawing::WeldContour::Convex : bulge < 0.0 ? drawing::WeldContour::Concave
                                                                            : drawing::WeldContour::None;
    out.arrow = side;
    if (ValueOf(weld, param::kBothSides) != 0.0) {
        out.other = side;
        out.staggered = ValueOf(weld, param::kStaggered) != 0.0 && !side.length.empty();
    }
    out.allAround = ValueOf(weld, param::kAllAround) != 0.0;
    out.tail = weld.text;
    return out;
}

kernel::Result<AnnotationSet> AnnotationsOf(const document::ICommandSession& session, const PartFeatures& part) {
    auto parsed = Parse(session.Record(kAnnotationsRecord));
    if (!parsed) {
        return parsed;
    }
    auto& set = parsed.value;
    std::vector<FeatureNode> welds;
    for (auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::Weld && document::IsActive(f)) {
            welds.push_back(std::move(f));
        }
    }
    const auto weldOf = [&](const Annotation& item) { return std::find_if(welds.begin(), welds.end(), [&](const auto& f) { return f.id == item.weld; }); };
    std::erase_if(set.items, [&](const Annotation& item) { return !item.weld.empty() && weldOf(item) == welds.end(); });
    if (set.items.empty() && !welds.empty()) {
        set.textHeight = SuggestTextHeight(part.Box());
    }
    for (auto& item : set.items) {
        if (!item.weld.empty()) {
            Follow(item, *weldOf(item), session, part.Unit());
        }
    }
    for (const auto& weld : welds) {
        if (std::any_of(set.items.begin(), set.items.end(), [&](const auto& item) { return item.weld == weld.id; })) {
            continue;
        }
        Annotation item;
        item.id = set.nextId++;
        item.weld = weld.id;
        item.hidden = ValueOf(weld, param::kSymbol, 1.0) == 0.0;
        Follow(item, weld, session, part.Unit());
        if (!item.on.empty() && part.Find(item.on.front())) {
            // Seen from the usual corner, above the front and the right side
            const math::Vec3 toward = math::Unit({1.0, -1.0, 1.0});
            Place(item, part, {toward, math::Unit({-1.0, 1.0, 2.0})}, set.textHeight, item.hidden ? std::vector<drawing::ModelAnnotation>{} : Shown(set, part));
        }
        set.items.push_back(std::move(item));
    }
    return parsed;
}

std::optional<FeatureNode> SolidWeldOf(const Annotation& symbol, const PartFeatures& part) {
    const auto* sign = std::get_if<drawing::Sign>(&symbol.content);
    const auto* weld = sign ? std::get_if<Weld>(sign) : nullptr;
    const bool isOnFaces = symbol.on.size() == 2 && !symbol.on[0].edge && !symbol.on[1].edge && part.Find(symbol.on[0]) && part.Find(symbol.on[1]);
    if (!weld || !symbol.weld.empty() || !isOnFaces) {
        return std::nullopt;
    }
    const auto& side = weld->arrow ? *weld->arrow : *weld->other;
    const auto pieces = PiecesOf(side.length);
    // Two different sides are two welds, and one side alone may be the one at the back.
    if (!pieces || !weld->arrow || (weld->other && !(*weld->other == side)) || (side.kind != WeldKind::Fillet && !IsGroove(side.kind))) {
        return std::nullopt;
    }
    FeatureNode f;
    f.type = FeatureType::Weld;
    f.name = "Weld";
    f.text = drawing::SplitTail(weld->tail).text;
    f.targetBodyId = symbol.on[0].body;
    f.targetFaceIds = {symbol.on[0].item};
    f.toolBodyId = symbol.on[1].body;
    f.toolFaceId = symbol.on[1].item;
    auto& p = f.parameters;
    p[param::kKind] = static_cast<double>(side.kind);
    p[param::kAllAround] = weld->allAround ? 1.0 : 0.0;
    p[param::kBothSides] = weld->other ? 1.0 : 0.0;
    p[param::kStaggered] = weld->staggered ? 1.0 : 0.0;
    p[param::kPieceLength] = pieces->each;
    p[param::kPitch] = pieces->pitch;
    p[param::kCount] = pieces->count;
    if (side.kind == WeldKind::Fillet) {
        const bool isThroat = side.size.starts_with('a');
        const auto legs = LegsOf(side.size, 0.0); // At this angle, a throat stays as it is
        if (!legs) {
            return std::nullopt;
        }
        p[param::kThroat] = isThroat ? 1.0 : 0.0;
        p[param::kLeg] = legs->first;
        p[param::kLeg2] = legs->second == legs->first ? 0.0 : legs->second;
    } else {
        p[param::kDepth] = NumberIn(side.size);
        p[param::kRootGap] = NumberIn(side.root);
        if (side.kind != WeldKind::Square) {
            const double angle = NumberIn(side.angle);
            p[param::kAngleDeg] = angle > 0.0 ? angle : 60.0;
        }
    }
    return f;
}

kernel::Result<std::vector<ProposedWeld>> ProposeSolidWelds(const document::ICommandSession& session, const std::vector<std::string>& bodyIds,
                                                            const document::WeldRule& rule) {
    using Out = kernel::Result<std::vector<ProposedWeld>>;
    const auto parsed = Parse(session.Record(kAnnotationsRecord));
    const PartFeatures part(session);
    const auto isMeant = [&](const std::string& body) { return std::find(bodyIds.begin(), bodyIds.end(), body) != bodyIds.end(); };
    struct Wanted {
        FeatureNode weld;
        int symbol = 0;
        int places = 1;
        double length = 0.0;
    };
    std::vector<Wanted> wanted;
    std::vector<ProposedWeld> out;
    const auto trial = session.Copy(); // Has the welds of the symbols, so that no joint is proposed twice
    for (const auto& item : parsed ? parsed.value.items : std::vector<Annotation>{}) {
        auto weld = SolidWeldOf(item, part);
        if (!weld || !isMeant(weld->targetBodyId) || !isMeant(weld->toolBodyId)) {
            continue;
        }
        if (weld->text.empty()) {
            weld->text = rule.filler;
        }
        const auto facts = document::DescribeWeld(*trial, *weld);
        if (!facts || !trial->AddFeature(*weld).ok) {
            continue;
        }
        const int places = drawing::SplitTail(std::get<Weld>(std::get<drawing::Sign>(item.content)).tail).places;
        wanted.push_back({*weld, item.id, places, facts.value.length});
        out.push_back({std::move(*weld), item.id});
    }
    auto others = document::ProposeWelds(*trial, bodyIds, rule);
    if (!others) {
        return Out::Failure(others.error);
    }
    for (auto& weld : others.value) {
        int symbol = 0;
        for (auto& each : wanted) {
            FeatureNode same = weld;
            same.parameters = each.weld.parameters;
            same.text = each.weld.text;
            const auto facts = each.places > 1 ? document::DescribeWeld(*trial, same) : kernel::Result<document::WeldFacts>::Failure("");
            if (facts && std::abs(facts.value.length - each.length) < 1.0e-3 * each.length) {
                weld = std::move(same);
                symbol = each.symbol;
                --each.places;
                break;
            }
        }
        out.push_back({std::move(weld), symbol});
    }
    return Out::Success(std::move(out));
}

AnnotationSet WithoutSymbols(AnnotationSet set, const std::vector<int>& symbols) {
    std::erase_if(set.items, [&](const Annotation& item) { return std::find(symbols.begin(), symbols.end(), item.id) != symbols.end(); });
    return set;
}

} // namespace spark3d::mbd
