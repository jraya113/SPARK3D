// The inputs of sweeps, lofts, ribs, and coils. See feature_form.hpp.
#include "feature_form.hpp"

#include "feature_form_loft.hpp"
#include "feature_inputs.hpp"
#include "sweep_table.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QListWidget>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

void FeatureForm::Sweep() {
    auto* sketch = Profile();
    Areas(sketch);
    const auto hasRail = static_cast<std::size_t>(std::max(0, Whole(param::kRails, 0)));
    const std::string path = start_.referenceFeatureIds.size() <= hasRail ? std::string() : start_.referenceFeatureIds.front();
    auto* line = SketchChoice("path", Tr("Path:"), Shape::Open, path, true);
    line->addItem(Tr("Edges of a body"));
    auto* edges = Pick("pathEdges", Tr("Path edges:"), Tr("Select edges that join end to end"), {Kind::Edge}, true);
    Fill(edges, Kind::Edge, start_.toolBodyId, start_.targetEdgeIds);
    if (!edges->items.empty() || line->count() < 3) {
        line->setCurrentIndex(line->count() - 1); // The only sketch is the profile.
    }
    OnChange([=, this]() { panel_.SetShown(edges->button, line->currentData().isNull()); });
    OnRead([line, edges](FeatureNode& f) {
        f.referenceFeatureIds.clear();
        f.targetEdgeIds.clear();
        f.toolBodyId.clear();
        if (edges->shown) {
            f.toolBodyId = edges->BodyId();
            f.targetEdgeIds = edges->Ids(Kind::Edge);
        } else {
            f.referenceFeatureIds = {line->currentData().toString().toStdString()};
        }
    });
    auto* follows = Choice(param::kParallel, "parallel", Tr("Orientation:"), {Tr("Follow Path: turns with the path"), Tr("Fixed: keeps its direction")}, 0);
    AsIcons(follows, {"sweep-follow-path", "sweep-parallel"});
    auto* rail = panel_.AddChoice(QStringLiteral("rail"), Tr("Guide rail:"), {Tr("None")});
    rail->setToolTip(Tr("A line beside the path. The profile turns so that the same side always points to it"));
    workspace_.AddReferences(rail, FeatureType::Sketch);
    workspace_.AddReferences(rail, FeatureType::Sketch3D);
    if (hasRail > 0 && !start_.referenceFeatureIds.empty()) {
        rail->setCurrentIndex(std::max(0, rail->findData(QString::fromStdString(start_.referenceFeatureIds.back()))));
    }
    auto* scale = Check(param::kScaleToRail, "scaleToRail", Tr("Grow with the distance to the rail"));
    auto* twist = Number(param::kTwistDeg, "twist", Tr("Twist:"), Unit::Angle, 0.0, -36000.0, 36000.0);
    twist->setToolTip(Tr("How far the profile turns from the start of the path to its end"));
    auto* taper = Angle(param::kTaperDeg, "taper", Tr("Taper:"), 0.0, -80.0, 80.0);
    taper->setToolTip(Tr("Positive makes the shape narrower towards its end"));
    auto* change = panel_.AddChoice(QStringLiteral("sizeAndTwist"), Tr("Size and twist:"), {Tr("Even"), Tr("From a table")});
    change->setCurrentIndex(start_.law.empty() ? 0 : 1);
    change->setToolTip(Tr("A table says how large and how far turned the profile is at places along the path"));
    sweepTable_ = std::make_shared<SweepTable>(panel_, start_.law);
    auto* table = sweepTable_.get();
    QObject::connect(table, &SweepTable::Changed, &panel_, [this]() { Changed(); });
    auto* straight = Check(param::kLawStraight, "lawStraight", Tr("Straight between the rows"));
    auto* result = ResultInputs(sketch, nullptr, true);
    const auto hasTable = [=]() {
        const bool isPlain = follows->currentIndex() != 0 || result->currentIndex() == result->count() - 1;
        return !isPlain && rail->currentIndex() == 0 && change->currentIndex() == 1;
    };
    OnChange([=, this]() {
        const bool isPlain = follows->currentIndex() != 0 || result->currentIndex() == result->count() - 1;
        const bool isFree = !isPlain && rail->currentIndex() == 0;
        panel_.SetShown(rail, !isPlain);
        panel_.SetShown(scale, !isPlain && rail->currentIndex() > 0);
        panel_.SetShown(change, isFree);
        panel_.SetShown(twist, isFree && !hasTable());
        panel_.SetShown(taper, isFree && !hasTable());
        table->SetShown(hasTable());
        panel_.SetShown(straight, hasTable());
    });
    OnRead([=](FeatureNode& f) {
        const bool isPlain = follows->currentIndex() != 0 || result->currentIndex() == result->count() - 1;
        Drop(f, {param::kRails});
        if (!isPlain && rail->currentIndex() > 0) {
            f.referenceFeatureIds.push_back(rail->currentData().toString().toStdString());
            f.parameters[param::kRails] = 1.0;
        } else {
            Drop(f, {param::kScaleToRail});
        }
        f.law = hasTable() ? table->Rows() : std::vector<kernel::LawPoint>();
        if (f.law.empty()) {
            Drop(f, {param::kLawStraight});
        }
        if (isPlain || hasTable() || rail->currentIndex() > 0 || twist->value() == 0.0) {
            Drop(f, {param::kTwistDeg});
        }
        if (isPlain || hasTable() || rail->currentIndex() > 0 || taper->value() == 0.0) {
            Drop(f, {param::kTaperDeg});
        }
    });
}

/// The questions of a Loft
class LoftForm final : public QObject {
public:
    explicit LoftForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    void AskSections();
    void AskRails();
    void AskEnds();
    QStringList CheckedRails();
    /// Whoever starts at a face usually wants to go on smoothly from it.
    void Follow(const PickField* face, QComboBox* condition);
    bool IsPlain();
    void OnInput();
    void ReadLoft(FeatureNode& f);

    FeatureForm& form_;
    QListWidget* sections_ = nullptr;
    std::vector<std::string> order_;
    std::vector<std::string> usedRails_;
    std::vector<std::string> used_;
    std::vector<std::string> lines_; // Open sketches that nothing uses
    bool onlyOpen_ = false;
    QListWidget* rails_ = nullptr;
    PickField* startFace_ = nullptr;
    PickField* endFace_ = nullptr;
    QComboBox* center_ = nullptr;
    QComboBox* ruled_ = nullptr;
    QComboBox* first_ = nullptr;
    ValueBox* firstWeight_ = nullptr;
    QComboBox* last_ = nullptr;
    ValueBox* lastWeight_ = nullptr;
    QComboBox* result_ = nullptr;
};

void LoftForm::Run() {
    AskSections();
    // Without closed sketches, the open ones can make a surface.
    AskRails();
    AskEnds();
    Follow(startFace_, first_);
    Follow(endFace_, last_);
    form_.OnChange([this] { OnInput(); });
    form_.OnRead([this](FeatureNode& f) { ReadLoft(f); });
    form_.panel_.SetSection(ParameterDialog::Section::Behavior);
    form_.loftPoints_ = std::make_shared<FeatureForm::LoftPoints>(
        form_, sections_, [this, center = center_]() { return center->currentIndex() <= 0; },
        [this, result = result_]() { return result->currentIndex() == result->count() - 1; });
    if (form_.IsNew() && onlyOpen_) {
        result_->setCurrentIndex(result_->count() - 1);
    }
}

void LoftForm::AskSections() {
    form_.panel_.SetSection(ParameterDialog::Section::Input);
    sections_ = form_.panel_.AddList(QStringLiteral("sections"), form_.Tr("Sections, in order:"), true);
    form_.panel_.SetSection(ParameterDialog::Section::Behavior);
    const auto features = form_.workspace_.session_.ListFeatures();
    order_ = form_.start_.referenceFeatureIds;
    const auto railCount = std::min(order_.size(), static_cast<std::size_t>(std::max(0, form_.Whole(param::kRails, 0))));
    usedRails_ = std::vector<std::string>(order_.end() - static_cast<std::ptrdiff_t>(railCount), order_.end());
    order_.resize(order_.size() - railCount);
    used_ = order_;
    for (const auto& f : features) {
        const bool inSpace = f.type == FeatureForm::FeatureType::Sketch3D && !f.curves.IsNull();
        if ((!inSpace && (f.type != FeatureForm::FeatureType::Sketch || !f.sketch)) || !document::IsActive(f) ||
            std::find(order_.begin(), order_.end(), f.id) != order_.end()) {
            continue;
        }
        order_.push_back(f.id);
        if (inSpace) {
            continue; // It may be a rail, so the user says what it is for.
        }
        const bool isPoint = document::ProfileOf(*f.sketch).empty() && document::LoosePointsOf(*f.sketch).size() == 1;
        const bool isTaken = std::any_of(features.begin(), features.end(), [&](const auto& user) {
            return user.referenceFeatureId == f.id ||
                   std::find(user.referenceFeatureIds.begin(), user.referenceFeatureIds.end(), f.id) != user.referenceFeatureIds.end();
        });
        if (form_.IsNew() && !isTaken && (isPoint || document::IsClosedProfile(*f.sketch))) {
            used_.push_back(f.id);
        } else if (form_.IsNew() && !isTaken && !document::ProfileOf(*f.sketch).empty()) {
            lines_.push_back(f.id);
        }
    }
}

void LoftForm::AskRails() {
    onlyOpen_ = used_.empty() && lines_.size() > 1;
    if (onlyOpen_) {
        used_ = lines_;
    }
    form_.panel_.SetSection(ParameterDialog::Section::Input);
    rails_ = form_.panel_.AddList(QStringLiteral("rails"), form_.Tr("Guide rails:"), false);
    rails_->setToolTip(form_.Tr("Lines from the first section to the last one that the sides follow. Each must touch every section"));
    // A bridge between two bodies begins and ends at their faces.
    startFace_ = form_.Pick("startFace", form_.Tr("Begin at a face:"), form_.Tr("Select a flat face, or leave this empty"),
                            {FeatureForm::Kind::Face}, false, true);
    endFace_ = form_.Pick("endFace", form_.Tr("End at a face:"), form_.Tr("Select a flat face, or leave this empty"),
                          {FeatureForm::Kind::Face}, false, true);
    if (!form_.start_.toolFaceId.empty()) {
        form_.Fill(startFace_, FeatureForm::Kind::Face, form_.start_.toolBodyId, {form_.start_.toolFaceId});
    }
    if (!form_.start_.targetFaceId.empty() && !form_.start_.toolBodyIds.empty()) {
        form_.Fill(endFace_, FeatureForm::Kind::Face, form_.start_.toolBodyIds.front(), {form_.start_.targetFaceId});
    }
    form_.OnRead([this, startFace = startFace_, endFace = endFace_](FeatureNode& f) {
        f.toolBodyId = startFace->BodyId();
        f.toolFaceId = startFace->FirstId();
        f.toolBodyIds.clear();
        if (!endFace->items.empty()) {
            f.toolBodyIds.push_back(endFace->BodyId());
        }
        f.targetFaceId = endFace->FirstId();
    });
    form_.panel_.SetSection(ParameterDialog::Section::Behavior);
    for (const auto& id : order_) {
        const auto f = form_.workspace_.session_.GetFeature(id);
        if (!f) {
            continue;
        }
        const bool isLine = f->sketch && !document::ProfileOf(*f->sketch).empty() && !document::IsClosedProfile(*f->sketch);
        if (isLine || f->type == FeatureForm::FeatureType::Sketch3D) {
            auto* rail = new QListWidgetItem(QString::fromStdString(f->name.empty() ? f->id : f->name));
            rail->setData(Qt::UserRole, QString::fromStdString(id));
            rail->setCheckState(std::find(usedRails_.begin(), usedRails_.end(), id) != usedRails_.end() ? Qt::Checked : Qt::Unchecked);
            rails_->addItem(rail);
        }
        auto* item = new QListWidgetItem(QString::fromStdString(f->name.empty() ? f->id : f->name));
        item->setData(Qt::UserRole, QString::fromStdString(id));
        item->setFlags((item->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsDropEnabled);
        item->setCheckState(std::find(used_.begin(), used_.end(), id) != used_.end() ? Qt::Checked : Qt::Unchecked);
        sections_->addItem(item);
    }
}

void LoftForm::AskEnds() {
    form_.OnRead([this, sections = sections_](FeatureNode& f) {
        f.referenceFeatureIds.clear();
        for (int i = 0; i < sections->count(); ++i) {
            if (sections->item(i)->checkState() == Qt::Checked) {
                f.referenceFeatureIds.push_back(sections->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
    });
    center_ = form_.panel_.AddChoice(QStringLiteral("centerline"), form_.Tr("Centerline:"), {form_.Tr("None")});
    form_.workspace_.AddReferences(center_, FeatureForm::FeatureType::Sketch);
    form_.workspace_.AddReferences(center_, FeatureForm::FeatureType::Sketch3D);
    if (!form_.start_.referenceFeatureId.empty()) {
        center_->setCurrentIndex(center_->findData(QString::fromStdString(form_.start_.referenceFeatureId)));
    }
    form_.OnRead([this, center = center_](FeatureNode& f) { f.referenceFeatureId = center->currentData().toString().toStdString(); });
    ruled_ = form_.Choice(param::kRuled, "ruled", form_.Tr("Sides:"), {form_.Tr("Smooth"), form_.Tr("Straight between sections")}, 0);
    const auto end = [this](const char* param, const char* condition, const char* weight, const QString& label) {
        auto* choice = form_.panel_.AddChoice(QString::fromLatin1(condition), label, {form_.Tr("Free"), form_.Tr("At a right angle")});
        choice->setToolTip(form_.Tr(
            "At a face, the sides go on smoothly from the faces around it. At a section that is a point, a right angle makes a rounded tip"));
        choice->setCurrentIndex(form_.Value(param, 0.0) > 0.0 ? 1 : 0);
        return std::pair(choice, form_.Number(param, weight, form_.Tr("Strength:"), FeatureForm::Unit::Ratio, 1.0, 0.01, 10.0));
    };
    const auto start = end(param::kStartWeight, "startCondition", "startWeight", form_.Tr("First section:"));
    const auto finish = end(param::kEndWeight, "endCondition", "endWeight", form_.Tr("Last section:"));
    // Clang cannot capture the names of a structured binding.
    first_ = start.first;
    firstWeight_ = start.second;
    last_ = finish.first;
    lastWeight_ = finish.second;
    result_ = form_.ResultInputs(center_, nullptr, true);
}

QStringList LoftForm::CheckedRails() {
    QStringList ids;
    for (int i = 0; i < rails_->count(); ++i) {
        if (rails_->item(i)->checkState() == Qt::Checked) {
            ids.push_back(rails_->item(i)->data(Qt::UserRole).toString());
        }
    }
    return ids;
}

void LoftForm::Follow(const PickField* face, QComboBox* condition) {
    form_.OnChange([this, face, condition, was = !face->items.empty()]() mutable {
        if (!face->items.empty() && !was) {
            condition->setCurrentIndex(1);
        }
        condition->setItemText(1, face->items.empty() ? form_.Tr("At a right angle") : form_.Tr("Smooth from the face"));
        was = !face->items.empty();
    });
}

bool LoftForm::IsPlain() {
    return ruled_->currentIndex() != 0 || center_->currentIndex() > 0 || result_->currentIndex() == result_->count() - 1;
}

void LoftForm::OnInput() {
    const bool plain = IsPlain();
    form_.panel_.SetShown(rails_, !plain && rails_->count() > 0);
    form_.panel_.SetShown(first_, !plain);
    form_.panel_.SetShown(firstWeight_, !plain && first_->currentIndex() == 1);
    form_.panel_.SetShown(last_, !plain);
    form_.panel_.SetShown(lastWeight_, !plain && last_->currentIndex() == 1);
    const QStringList taken = plain ? QStringList() : CheckedRails();
    for (int i = 0; i < sections_->count(); ++i) { // A rail cannot be a section as well.
        auto* item = sections_->item(i);
        const bool isRail = taken.contains(item->data(Qt::UserRole).toString());
        item->setFlags(isRail ? item->flags() & ~Qt::ItemIsEnabled : item->flags() | Qt::ItemIsEnabled);
        if (isRail) {
            item->setCheckState(Qt::Unchecked);
        }
    }
}

void LoftForm::ReadLoft(FeatureNode& f) {
    const QStringList taken = IsPlain() ? QStringList() : CheckedRails();
    for (const auto& id : taken) {
        f.referenceFeatureIds.push_back(id.toStdString());
    }
    f.parameters[param::kRails] = static_cast<double>(taken.size());
    if (taken.empty()) {
        Drop(f, {param::kRails});
    }
    if (IsPlain() || first_->currentIndex() == 0) {
        Drop(f, {param::kStartWeight});
    }
    if (IsPlain() || last_->currentIndex() == 0) {
        Drop(f, {param::kEndWeight});
    }
}

void FeatureForm::Loft() {
    (new LoftForm(*this))->Run();
}

void FeatureForm::Rib() {
    Profile(Shape::Open);
    TargetBody(Tr("Select the body to support"));
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 3.0);
    auto* grow = Choice(param::kGrow, "grow", Tr("Grows:"), {Tr("Within the sketch plane"), Tr("At a right angle to the sketch")}, 0);
    AsIcons(grow, {"rib-within", "rib-normal"});
    Check(param::kFlipped, "flipped", Tr("To the other side"));
    auto* draft = Angle(param::kTaperDeg, "taper", Tr("Draft angle:"), 0.0, 0.0, 45.0);
    OnChange([=, this]() { panel_.SetShown(draft, grow->currentIndex() == 1); });
    OnRead([=](FeatureNode& f) {
        if (grow->currentIndex() == 0) {
            Drop(f, {param::kTaperDeg});
        }
    });
}

void FeatureForm::Coil() {
    auto* sketch = Profile();
    Areas(sketch);
    AxisLine(sketch);
    using document::CoilMethod;
    auto* method = Choice(param::kMethod, "method", Tr("Method:"), {Tr("Pitch and turns"), Tr("Turns and height"), Tr("Pitch and height"), Tr("Spiral")}, 0);
    AsIcons(method, {"coil-pitch-turns", "coil-turns-height", "coil-pitch-height", "coil-spiral"});
    auto* pitch = Length(param::kPitch, "pitch", Tr("Pitch:"), 5.0);
    auto* turns = Number(param::kTurns, "turns", Tr("Turns:"), Unit::Ratio, 5.0, 0.01, 1000.0);
    auto* height = Positive(param::kHeight, "height", Tr("Height:"), 25.0);
    auto* taper = Angle(param::kTaperDeg, "taper", Tr("Taper:"), 0.0, -80.0, 80.0);
    Check(param::kLeftHanded, "leftHanded", Tr("Left-handed"));
    struct End {
        QCheckBox* flat;
        ValueBox* fade;
        ValueBox* level;
        const char* fadeName;
        const char* levelName;
    };
    const auto end = [this](const char* name, const QString& label, const char* fadeName, const char* levelName) {
        const QString object = QString::fromLatin1(name);
        auto* flat = panel_.AddCheck(object, label, Value(fadeName, 0.0) + Value(levelName, 0.0) > 0.0);
        const bool stored = flat->isChecked();
        return End{flat, Angle(fadeName, qPrintable(object + QStringLiteral("Fade")), Tr("Transition angle:"), stored ? 0.0 : 90.0, 0.0, 3600.0),
                   Angle(levelName, qPrintable(object + QStringLiteral("Flat")), Tr("Flat angle:"), stored ? 0.0 : 90.0, 0.0, 3600.0), fadeName, levelName};
    };
    const std::array<End, 2> ends{end("flatStart", Tr("Flat at the start"), param::kStartFade, param::kStartFlat),
                                  end("flatEnd", Tr("Flat at the end"), param::kEndFade, param::kEndFlat)};
    OnChange([=, this]() {
        const auto now = static_cast<CoilMethod>(method->currentIndex());
        panel_.SetShown(pitch, now != CoilMethod::TurnsHeight);
        panel_.SetShown(turns, now != CoilMethod::PitchHeight);
        panel_.SetShown(height, now == CoilMethod::TurnsHeight || now == CoilMethod::PitchHeight);
        panel_.SetShown(taper, now != CoilMethod::Spiral);
        for (const auto& each : ends) {
            panel_.SetShown(each.flat, now != CoilMethod::Spiral);
            panel_.SetShown(each.fade, now != CoilMethod::Spiral && each.flat->isChecked());
            panel_.SetShown(each.level, now != CoilMethod::Spiral && each.flat->isChecked());
        }
    });
    OnRead([=](FeatureNode& f) {
        const auto now = static_cast<CoilMethod>(method->currentIndex());
        if (now == CoilMethod::PitchTurns || now == CoilMethod::Spiral) {
            Drop(f, {param::kHeight});
        }
        if (now == CoilMethod::Spiral) {
            Drop(f, {param::kTaperDeg});
        }
        for (const auto& each : ends) {
            if (now == CoilMethod::Spiral || !each.flat->isChecked()) {
                Drop(f, {each.fadeName, each.levelName});
            }
        }
    });
    ResultInputs(sketch);
}

} // namespace spark3d::ui::desktop
