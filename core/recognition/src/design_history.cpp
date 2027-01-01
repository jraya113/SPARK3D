#include "spark3d/recognition/design_history.hpp"

#include "design_replay.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepGProp_Face.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::recognition::replay {

using cadir::At;
using cadir::Kind;
using cadir::Text;

namespace {

constexpr double kNoMatch = 1.0e99;

} // namespace

std::optional<gp_Dir> NormalAt(const TopoDS_Face& face, const gp_Pnt& p) {
    GeomAPI_ProjectPointOnSurf nearest(p, BRep_Tool::Surface(face));
    if (nearest.NbPoints() < 1) {
        return std::nullopt;
    }
    double u = 0.0;
    double v = 0.0;
    nearest.LowerDistanceParameters(u, v);
    gp_Pnt at;
    gp_Vec normal;
    BRepGProp_Face(face).Normal(u, v, at, normal);
    return normal.Magnitude() > 1.0e-12 ? std::optional(gp_Dir(normal)) : std::nullopt;
}

RebuiltHistory Replay::Run() {
    RebuiltHistory out;
    const auto& steps = design_.Steps();
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const Json* step = steps[i];
        const Json& operation = At(*step, {"definition", "operation"});
        const std::string kind = Kind(operation);
        if (kind == "sketch") {
            lastSketch_ = Text(At(operation, "value"));
            continue;
        }
        if (kind == "datum" || IsNote(operation)) {
            continue;
        }
        nextSketches_.clear();
        for (std::size_t j = i + 1; j < steps.size(); ++j) {
            const Json& next = At(*steps[j], {"definition", "operation"});
            if (Kind(next) == "sketch") {
                nextSketches_.push_back(Text(At(next, "value")));
            } else if (Text(At(next, {"value", "kind", "value"})) != "sldprt:flatten_bend") {
                break;
            }
        }
        if (design_.IsTrue(At(*step, "suppressed"))) {
            ++out.suppressed;
            continue;
        }
        ++out.steps;
        if (!out.problem.empty()) {
            continue; // Only counts the rest
        }
        name_ = Text(At(*step, "name"));
        isPartlyRead_ = !At(*step, "unstated").is_null();
        try {
            if (deadline_.Passed()) {
                throw Problem{"it took too long"};
            }
            Make(kind, At(operation, "value"), Text(At(*step, "id")));
            ++out.rebuilt;
        } catch (const NoEffect&) {
            --out.steps;
            ++out.suppressed;
        } catch (const Problem& problem) {
            out.problem = problem.why;
        } catch (const Standard_Failure&) {
            out.problem = "its shape could not be made";
        }
        if (!out.problem.empty()) {
            out.problemStep = name_;
        }
    }
    out.features = Features();
    return out;
}

void Replay::Make(const std::string& kind, const Json& what, const std::string& id) {
    if (kind == "extrude") {
        Extrude(what);
    } else if (kind == "revolve") {
        Revolve(what);
    } else if (kind == "hole") {
        Hole(what);
    } else if (kind == "fillet" || kind == "chamfer") {
        RoundOrBevel(what, kind == "chamfer");
    } else if (kind == "shell") {
        Shell(what);
    } else if (kind == "pattern") {
        Pattern(what);
    } else if (kind == "sheet_metal") {
        SheetMetal(what);
    } else {
        throw Problem{"steps of this kind are not supported yet"};
    }
    if (!Features().empty()) {
        made_[id] = Features().back().id;
    }
}

double Replay::DifferenceFromOriginal() const {
    const TopoDS_Shape body = Body();
    const TopoDS_Shape more = Cut(body, original_);
    const TopoDS_Shape less = Cut(original_, body);
    if (more.IsNull() || less.IsNull()) {
        return kNoMatch;
    }
    // Two shapes that lie on each other almost everywhere can confuse Open CASCADE. Then the two
    // rests do not fit to the volumes, and those say more.
    const double apart = VolumeOf(body) - VolumeOf(original_);
    const double extra = VolumeOf(more);
    const double missing = VolumeOf(less);
    const bool fits = std::abs(extra - missing - apart) < 1.0e-4 * VolumeOf(original_);
    return fits ? extra + missing : std::abs(apart);
}

void Replay::AddOneOf(const std::vector<Candidate>& candidates, bool compare, const std::string& otherwise) {
    const Candidate* best = nullptr;
    double least = kNoMatch;
    std::string why;
    for (const auto& candidate : candidates) {
        if (deadline_.Passed()) {
            throw Problem{"it took too long"};
        }
        if (!Add(candidate, std::nullopt)) {
            why = why.empty() ? AddError() : why;
            continue;
        }
        if (!compare || candidates.size() == 1) {
            return;
        }
        const double difference = DifferenceFromOriginal();
        TakeBack(candidate.size());
        if (!best || difference < least - 1.0e-6) {
            best = &candidate;
            least = difference;
        }
    }
    if (!best || !Add(*best, std::nullopt)) {
        throw Problem{why.empty() ? otherwise : otherwise + ": " + why};
    }
}

FeatureNode Replay::Step(FeatureType type, const char* usual) {
    FeatureNode f = NewFeature(type, usual);
    SetBody(f);
    if (!name_.empty()) {
        f.name = name_;
    }
    return f;
}

PlacedSketch Replay::Keep(const std::string& id, FeatureNode node, const ProfileSketch& drawing, PlacedSketch out) {
    node.sketch = std::make_shared<const document::SketchData>(drawing.Finish());
    if (!name_.empty()) {
        node.name = "Sketch of " + name_;
    }
    if (!Add({node}, std::nullopt)) {
        throw Problem{"its sketch could not be placed"};
    }
    out.feature = node.id;
    if (!id.empty()) {
        sketches_[id] = out;
    }
    return out;
}

void Replay::Refuse(const Json& what, std::initializer_list<std::pair<const char*, const char*>> options) {
    for (const auto& [key, name] : options) {
        if (!At(what, key).is_null()) {
            throw Problem{std::string("it has ") + name + ", which is not supported yet"};
        }
    }
}

FeatureNode Replay::Again(const FeatureNode& f, std::string name) {
    FeatureNode next = Step(f.type, "Flange");
    next.parameters = f.parameters;
    next.name = std::move(name);
    return next;
}

} // namespace spark3d::recognition::replay

namespace spark3d::recognition {

using namespace replay;
using cadir::At;
using cadir::Design;
using cadir::Json;
using cadir::Kind;
using cadir::Text;
using document::FeatureNode;
using document::FeatureType;

kernel::Result<RebuiltHistory> RebuildHistory(std::string_view cadir, const kernel::Shape& original,
                                              const RecognitionOptions& options) {
    using Out = kernel::Result<RebuiltHistory>;
    const TopoDS_Shape& part = kernel::OcctShape(original);
    if (SolidsIn(part).size() != 1) {
        return Out::Failure("Only the history of a single solid can be rebuilt");
    }
    try {
        const Design design(cadir);
        if (design.Steps().empty()) {
            return Out::Failure("The file has no design history");
        }
        const auto begin = std::chrono::steady_clock::now();
        RebuiltHistory best;
        for (std::size_t sheet = 0;; ++sheet) {
            RecognitionOptions left = options;
            left.secondsAtMost -= std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
            if (sheet > 0 && left.secondsAtMost <= 0.0) {
                break;
            }
            Replay replay(design, part, left, sheet);
            auto out = replay.Run();
            if (options.cancelled != nullptr && *options.cancelled) {
                return Out::Failure("Cancelled");
            }
            if (out.steps == 0) {
                return Out::Failure("The file has no design history");
            }
            if (out.problem.empty()) {
                const auto comparison = CompareSolids(original, kernel::FromOcctShape(replay.Body()));
                if (comparison) {
                    out.comparison = comparison.value;
                    out.complete = out.comparison.Matches();
                }
                if (!out.complete) {
                    out.problem = "The rebuilt shape is not the same as the one in the file";
                }
            }
            const bool goOn = !out.complete && replay.HasOtherSheets();
            if (sheet == 0 || out.complete || out.rebuilt > best.rebuilt) {
                best = std::move(out);
            }
            if (!goOn) {
                break;
            }
        }
        return Out::Success(std::move(best));
    } catch (const Json::exception&) {
        return Out::Failure("The design history could not be read");
    } catch (const Standard_Failure&) {
        return Out::Failure("The design history could not be rebuilt");
    }
}

} // namespace spark3d::recognition
