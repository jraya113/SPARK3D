#include "openrocket_importer.hpp"

#include "openrocket_parts.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/openrocket_import.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/rocketry/openrocket_file.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document::openrocket {

namespace {

constexpr double kSmallestEnd = 0.5e-3;   // Radius of a tail that ends in a point

} // namespace

RocketImporter::RocketImporter(const Node& root, const std::vector<rocketry::Motor>& motors)
    : root_(root), rocket_(*root.Child("rocket")), motors_(motors) {}

kernel::Result<ImportedRocket> RocketImporter::Run() {
    using Out = kernel::Result<ImportedRocket>;
    out_.name = rocket_.Text("name");
    if (auto error = ReadBody(); !error.empty()) {
        return Out::Failure(std::move(error));
    }
    FindMotors();
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        if (auto error = AddPiece(i); !error.empty()) {
            return Out::Failure(NameOf(*pieces_[i].node) + ": " + error);
        }
    }
    for (auto& stage : stages_) {
        if (stage.tube) {
            AddMount(stage);
        }
    }
    JoinSingleFins();
    for (auto& item : items_) {
        if (!item.used) {
            AddItem(item);
        }
    }
    for (const auto& beside : besides_) {
        AddBeside(beside);
    }
    ReadFlight();
    out_.state.properties["rocketFlight"] = rocketry::WriteFlightSetup(out_.flight);
    return Out::Success(std::move(out_));
}

void RocketImporter::Note(const std::string& text) {
    if (noted_.insert(text).second) {
        out_.notes.push_back(text);
    }
}

std::string RocketImporter::ReadBody() {
    double at = 0.0;
    auto& stages = fileStages_;
    if (carrier_) {
        stages.push_back(beside_.node);
    } else {
        std::ranges::copy_if(PartsIn(rocket_), std::back_inserter(stages), [](const auto* s) { return Is(*s, "stage"); });
    }
    for (std::size_t i = 0; i < stages.size(); ++i) {
        const auto* s = stages[i];
        for (const auto* n : PartsIn(*s)) {
            if (!IsBody(*n) || n->Number("length", 0.0) <= 0.0) {
                continue;
            }
            Piece p = ReadPiece(*n);
            p.stage = i;
            p.start = at;
            at = p.End();
            pieces_.push_back(std::move(p));
        }
    }
    FindRadii(pieces_);
    const bool hasNose =
        !pieces_.empty() && Is(*pieces_.front().node, "nosecone") && pieces_.front().section.aftRadius > 0.0;
    if (!hasNose && !carrier_) {
        return "The rocket does not start with a nose cone";
    }
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        const auto& p = pieces_[i];
        const double factor = weights_.FactorOf(*p.node, weights_.FactorOf(*stages[p.stage], beside_.factor, 0.0), p.Inner());
        pieceMass_.push_back(weights_.OwnMass(*p.node, p.Inner()) * factor);
        Collect(*p.node, i, p.start, p.section.length, p.Inner(), factor);
    }
    return hasNose ? std::string() : "It does not start with a nose cone";
}

void RocketImporter::Collect(const Node& host, std::size_t piece, double start, double length, double inner, double factor) {
    for (const auto* n : PartsIn(host)) {
        if (IsBeside(*n)) {
            besides_.push_back({n, piece, factor});
            continue;
        }
        Item item;
        item.node = n;
        item.parent = &host;
        item.piece = piece;
        item.length = LengthOf(*n);
        item.start = StartOf(*n, item.length, start, length);
        item.around = weights_.Around(*n, host, inner);
        const double own = weights_.FactorOf(*n, factor, item.around);
        item.mass = weights_.OwnMass(*n, item.around) * own;
        items_.push_back(item);
        Collect(*n, piece, item.start, item.length, InnerRadius(*n, inner), own);
    }
}

FeatureNode RocketImporter::Part(FeatureType type, const std::string& name, const std::string& joins) {
    FeatureNode f;
    f.type = type;
    f.name = name;
    f.toolBodyId = joins;
    return f;
}

std::string RocketImporter::Add(FeatureNode f, std::string* bodyId) {
    auto& state = out_.state;
    f.id = "feat_" + std::to_string(state.nextFeatureNum);
    if (f.type != FeatureType::RocketLoad) {
        f.outputBodyId = "body_" + std::to_string(state.nextBodyNum);
    }
    if (auto problem = RocketPartProblem(state.features, f); !problem.empty()) {
        return problem;
    }
    ++state.nextFeatureNum;
    state.nextBodyNum += f.outputBodyId.empty() ? 0 : 1;
    if (bodyId) {
        *bodyId = f.outputBodyId;
    }
    state.features.push_back(std::move(f));
    return {};
}

void RocketImporter::SetWeight(FeatureNode& f, double density, double volume, double mass) {
    if (density > 0.0 && std::abs(density * volume - mass) <= 0.005 * mass) {
        f.parameters[param::kDensity] = density;
    } else {
        f.parameters[param::kMass] = std::max(1.0e-6, kGrams * mass);
    }
}

std::string RocketImporter::AddPiece(std::size_t index) {
    Piece& p = pieces_[index];
    BodySection& s = p.section;
    const Node& n = *p.node;
    NoteTypedValues(n);
    const bool nose = index == 0;
    const bool tube = Is(n, "bodytube");
    const bool solid = s.wallThickness >= std::max(s.foreRadius, s.aftRadius);
    auto f = Part(nose ? FeatureType::RocketNose : tube ? FeatureType::RocketTube
                                                        : FeatureType::RocketTransition,
                  NameOf(n), nose ? std::string() : pieces_[index - 1].bodyId);
    auto& v = f.parameters;
    v[param::kLength] = kMm * s.length;
    v[param::kThickness] = solid ? 0.0 : kMm * s.wallThickness;
    if (nose) {
        if (carrier_) {
            SetPlace(f);
        } else {
            f.origin = {0.0, 0.0, kMm * Tail()}; // The rocket stands on the ground.
        }
        v[param::kDiameter] = 2.0 * kMm * s.aftRadius;
    } else {
        if (s.foreRadius <= 0.0) {
            s.foreRadius = kSmallestEnd;
        }
        v[param::kDiameter] = 2.0 * kMm * s.foreRadius;
    }
    double volume = Volume(s);
    if (!tube) {
        if (!nose && s.aftRadius <= 0.0) {
            s.aftRadius = kSmallestEnd;
        }
        v[param::kKind] = static_cast<double>(s.shape);
        v[param::kShapeParameter] =
            std::clamp(s.shapeParameter, s.shape == NoseShape::PowerSeries ? 0.1 : 0.0,
                       s.shape == NoseShape::HaackSeries ? 1.0 / 3.0 : 1.0);
        const auto wall = [](const Shoulder& shoulder, double radius) {
            return std::max(0.0, radius - shoulder.radius - kShoulderPlay);
        };
        const double fit = p.rear.length > 0.0    ? wall(p.rear, s.aftRadius)
                           : p.front.length > 0.0 ? wall(p.front, s.foreRadius)
                                                  : 0.5e-3;
        v[param::kFitWall] = kMm * fit;
        v[param::kShoulderLength] = kMm * (nose ? p.rear.length : p.front.length);
        if (!nose) {
            v[param::kDiameterEnd] = 2.0 * kMm * s.aftRadius;
            v[param::kShoulderLength2] = kMm * p.rear.length;
        }
        for (const auto& [shoulder, radius] : {std::pair{p.front, s.foreRadius}, std::pair{p.rear, s.aftRadius}}) {
            const double outer = radius - fit - kShoulderPlay;
            volume += TubeVolume(shoulder.length, outer, solid ? 0.0 : std::max(0.0, outer - s.wallThickness));
        }
    }
    if (const int material = MaterialOf(n); material >= 0) {
        v[param::kMaterial] = material; // Its strength counts too.
    }
    SetWeight(f, Density(n), volume, pieceMass_[index]);
    if (index > 0 && p.stage > pieces_[index - 1].stage) {
        v[param::kNewStage] = 1.0;
    }
    auto problem = Add(f, &p.bodyId);
    if (!problem.empty() && !tube) { // The shoulders do not fit. Their weight stays.
        f.parameters[param::kShoulderLength] = 0.0;
        if (!nose) {
            f.parameters[param::kShoulderLength2] = 0.0;
        }
        f.parameters.erase(param::kDensity);
        f.parameters[param::kMass] = std::max(1.0e-6, kGrams * pieceMass_[index]);
        problem = Add(f, &p.bodyId);
        if (problem.empty()) {
            Note(NameOf(n) + " has no shoulder here, because the shoulder of the design does not fit.");
        }
    }
    return problem;
}

double RocketImporter::Tail() const {
    double tail = pieces_.back().End();
    for (const auto& beside : besides_) {
        const double length = LengthBeside(*beside.node);
        const Piece& carrier = pieces_[beside.piece];
        tail = std::max(tail, StartOf(*beside.node, length, carrier.start, carrier.section.length) + length);
    }
    return tail;
}

void RocketImporter::SetPlace(FeatureNode& f) {
    const Node& n = *beside_.node;
    const double length = pieces_.back().End();
    const double start = StartOf(n, length, carrier_->start, carrier_->section.length);
    const auto* across = n.Child("radiusoffset");
    const std::string method = across ? across->Attribute("method") : std::string();
    double widest = 0.0;
    for (const auto& p : pieces_) {
        widest = std::max({widest, p.section.foreRadius, p.section.aftRadius});
    }
    const double by = n.Number("radiusoffset", 0.0);
    const double distance = method == "free"      ? by
                            : method == "surface" ? carrier_->section.aftRadius + widest
                                                  : carrier_->section.aftRadius + widest + by;
    const double gap = distance - carrier_->section.aftRadius - pieces_.front().section.aftRadius;
    if (gap < -1.0e-5) {
        Note(NameOf(n) + " reaches into the tube that carries it in the design. Here it touches it.");
    }
    f.toolBodyId = carrier_->bodyId;
    f.name = NameOf(n); // The nose stands for the whole group, as that of a rocket does.
    auto& v = f.parameters;
    v[param::kCount] = Instances(n);
    v[param::kOffset] = kMm * (start - carrier_->start);
    v[param::kGap] = kMm * std::max(0.0, gap);
    v[param::kTurnDeg] = TurnOf(n, 0.0);
    const bool never = Configured(n, "separationconfiguration").Text("separationevent") == "never";
    v[param::kStaysOn] = Is(n, "podset") || never ? 1.0 : 0.0;
}

void RocketImporter::AddBeside(const Beside& beside) {
    const Node& n = *beside.node;
    const Piece& carrier = pieces_[beside.piece];
    if (carrier_ || !Is(*carrier.node, "bodytube")) {
        Note("Left out: " + NameOf(n) + ". Side boosters and pods only fit on a tube of the rocket itself.");
        return;
    }
    RocketImporter side(root_, motors_);
    side.beside_ = beside;
    side.carrier_ = &carrier;
    side.configuration_ = configuration_;
    side.noted_ = noted_;
    side.out_ = out_;
    if (const auto problem = side.RunBeside(); !problem.empty()) {
        // Nothing of it was kept, so its weight goes into the tube.
        Note(NameOf(n) + " counts with its weight only. " + problem + ".");
        Item all;
        all.node = &n;
        all.length = LengthBeside(n);
        all.start = StartOf(n, all.length, carrier.start, carrier.section.length);
        for (const double mass : side.pieceMass_) {
            all.mass += Instances(n) * mass;
        }
        for (const auto& item : side.items_) {
            all.mass += Instances(n) * item.mass;
        }
        AddLoad(all);
        return;
    }
    out_ = std::move(side.out_);
    noted_ = std::move(side.noted_);
}

std::string RocketImporter::RunBeside() {
    if (auto error = ReadBody(); !error.empty()) {
        return error;
    }
    const std::string usual = configuration_;
    FindMotors();
    configuration_ = usual;
    stages_.front().motor = stages_.front().mount ? MotorIn(*stages_.front().mount, usual) : nullptr;
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        if (auto error = AddPiece(i); !error.empty()) {
            return error;
        }
    }
    if (stages_.front().tube) {
        AddMount(stages_.front());
    }
    JoinSingleFins();
    for (auto& item : items_) {
        if (!item.used) {
            AddItem(item);
        }
    }
    for (const auto& beside : besides_) {
        AddBeside(beside);
    }
    ReadSideFlight();
    return {};
}

} // namespace spark3d::document::openrocket

namespace spark3d::document {

kernel::Result<ImportedRocket> ImportOpenRocket(std::string_view bytes, const std::vector<rocketry::Motor>& motors) {
    const auto file = rocketry::ReadOpenRocketFile(bytes);
    if (!file.error.empty()) {
        return kernel::Result<ImportedRocket>::Failure(file.error);
    }
    return openrocket::RocketImporter(file.root, motors).Run();
}

} // namespace spark3d::document
