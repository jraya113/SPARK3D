// The inputs of Fillet. See feature_form.hpp.
#include "feature_form.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

namespace {

/// Takes the last `count` items off a list.
std::vector<std::string> TakeLast(std::vector<std::string>& ids, int count) {
    const auto many = std::min(ids.size(), static_cast<std::size_t>(std::max(0, count)));
    const auto from = ids.end() - static_cast<std::ptrdiff_t>(many);
    std::vector<std::string> taken(from, ids.end());
    ids.erase(from, ids.end());
    return taken;
}

void Drop(FeatureNode& f, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        f.parameters.erase(name);
        f.formulas.erase(name);
    }
}

} // namespace

PickField* FeatureForm::RoundedEdges() {
    auto* edges = Pick("edges", Tr("Edges:"), Tr("Select edges, or faces to use all of their edges"), {Kind::Edge, Kind::Face}, true);
    edges->mixed = true;
    Fill(edges, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    Fill(edges, Kind::Face, start_.targetBodyId, start_.targetFaceIds);
    OnRead([edges](FeatureNode& f) {
        f.targetBodyId = edges->BodyId();
        f.targetEdgeIds = edges->Ids(Kind::Edge);
        f.targetFaceIds = edges->Ids(Kind::Face);
    });
    return edges;
}

/// The questions of a Fillet
class FilletForm final : public QObject {
public:
    explicit FilletForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    struct Set {
        QCheckBox* used = nullptr;
        PickField* edges = nullptr;
        QWidget* radius = nullptr;
    };

    void AskEdges();
    void AskSizes();
    void AskSets();
    bool IsVariable();
    bool TakesAll();
    void OnInput();
    void ReadFillet(FeatureNode& f);

    FeatureForm& form_;
    bool wasFull_ = false;
    std::vector<std::string> otherSide_;
    std::vector<std::string> between_;
    std::vector<std::string> oneSide_;
    std::array<std::vector<std::string>, param::kSetEdges.size()> setEdges_;
    QComboBox* kind_ = nullptr;
    PickField* edges_ = nullptr;
    PickField* body_ = nullptr;
    PickField* first_ = nullptr;
    PickField* middle_ = nullptr;
    PickField* second_ = nullptr;
    QComboBox* size_ = nullptr;
    ValueBox* radius_ = nullptr;
    QCheckBox* smooth_ = nullptr;
    QCheckBox* variable_ = nullptr;
    ValueBox* end_ = nullptr;
    QCheckBox* inside_ = nullptr;
    ValueBox* middleRadius_ = nullptr;
    ValueBox* place_ = nullptr;
    QCheckBox* flipped_ = nullptr;
    QCheckBox* rounds_ = nullptr;
    QCheckBox* fillets_ = nullptr;
    std::array<Set, param::kSetEdges.size()> sets_;
};

void FilletForm::Run() {
    // The faces of a full round and the edges of further sets are parts of the same two lists.
    wasFull_ = form_.Whole(param::kMiddleFaces, 0) > 0;
    if (wasFull_) {
        otherSide_ = TakeLast(form_.start_.targetFaceIds, form_.Whole(param::kSideFaces, 0));
        between_ = TakeLast(form_.start_.targetFaceIds, form_.Whole(param::kMiddleFaces, 0));
        oneSide_.swap(form_.start_.targetFaceIds);
    }
    for (std::size_t s = setEdges_.size(); s-- > 0;) {
        setEdges_.at(s) = TakeLast(form_.start_.targetEdgeIds, form_.Whole(param::kSetEdges.at(s), 0));
    }

    AskEdges();

    AskSizes();

    AskSets();

    form_.OnChange([this] { OnInput(); });
    form_.OnRead([this](FeatureNode& f) { ReadFillet(f); });
}

void FilletForm::AskEdges() {
    form_.panel_.SetSection(ParameterDialog::Section::Input);
    kind_ = form_.panel_.AddChoice(QStringLiteral("filletKind"), form_.Tr("Fillet:"),
                                   {form_.Tr("Edges"), form_.Tr("Full round: a face between two others")});
    kind_->setCurrentIndex(wasFull_ ? 1 : 0);
    form_.AsIcons(kind_, {"fillet", "full-round"});
    edges_ = form_.RoundedEdges();
    body_ = form_.Pick("roundedBody", form_.Tr("Body:"), form_.Tr("Select the body with the edges"), {FeatureForm::Kind::Body});
    if (!form_.start_.targetBodyId.empty()) {
        form_.Fill(body_, FeatureForm::Kind::Body, {}, {form_.start_.targetBodyId});
    } else if (const auto bodies = form_.workspace_.session_.ListBodies(); body_->items.empty() && bodies.size() == 1) {
        form_.Fill(body_, FeatureForm::Kind::Body, {}, {bodies.front().id});
    }
    first_ = form_.Pick("firstSide", form_.Tr("One side:"), form_.Tr("Select the face on one side"), {FeatureForm::Kind::Face}, true, true);
    middle_ = form_.Pick("middleFace", form_.Tr("Face to round:"), form_.Tr("Select the face between both sides"),
                         {FeatureForm::Kind::Face}, true, true);
    second_ = form_.Pick("secondSide", form_.Tr("Other side:"), form_.Tr("Select the face on the other side"), {FeatureForm::Kind::Face}, true, true);
    form_.Fill(first_, FeatureForm::Kind::Face, form_.start_.targetBodyId, oneSide_);
    form_.Fill(middle_, FeatureForm::Kind::Face, form_.start_.targetBodyId, between_);
    form_.Fill(second_, FeatureForm::Kind::Face, form_.start_.targetBodyId, otherSide_);
}

void FilletForm::AskSizes() {
    form_.panel_.SetSection(ParameterDialog::Section::Behavior);
    size_ = form_.Choice(param::kChord, "size", form_.Tr("Size:"), {form_.Tr("Radius"), form_.Tr("Width of the rounding")}, 0);
    radius_ = form_.Positive(param::kRadius, "radius", form_.Tr("Radius or width:"), 2.0);
    form_.ArrowAtEdge("radius", radius_, edges_);
    smooth_ = form_.Check(param::kSmooth, "smooth", form_.Tr("Smooth curvature (G2)"));
    smooth_->setToolTip(form_.Tr("The rounding goes on evenly from the faces beside it, so that reflections run over it without a step"));
    variable_ = form_.panel_.AddCheck(QStringLiteral("variable"), form_.Tr("Change the radius along the edge"),
                                      form_.Value(param::kRadius2, 0.0) > 0.0 || form_.Value(param::kMiddleRadius, 0.0) > 0.0);
    end_ = form_.Positive(param::kRadius2, "radius2", form_.Tr("Radius at the end:"), form_.IsNew() ? 4.0 : form_.Value(param::kRadius, 4.0));
    inside_ = form_.panel_.AddCheck(QStringLiteral("between"), form_.Tr("Another radius in between"), form_.Value(param::kMiddleRadius, 0.0) > 0.0);
    middleRadius_ = form_.Positive(param::kMiddleRadius, "middleRadius", form_.Tr("Radius in between:"), 3.0);
    place_ = form_.Number(param::kMiddleAt, "middleAt", form_.Tr("Its place, in % of the edge:"), FeatureForm::Unit::Ratio, 50.0, 1.0, 99.0);
    flipped_ = form_.Check(param::kFlipped, "flipped", form_.Tr("Start at the other end"));
    rounds_ = form_.Check(param::kAllRounds, "allRounds", form_.Tr("All rounds: every outer edge of the body"));
    fillets_ = form_.Check(param::kAllFillets, "allFillets", form_.Tr("All fillets: every inner corner of the body"));
}

void FilletForm::AskSets() {
    for (std::size_t s = 0; s < sets_.size(); ++s) {
        const QString number = QString::number(s + 2);
        auto& set = sets_.at(s);
        set.used = form_.panel_.AddCheck(QStringLiteral("set") + number, form_.Tr("Add edge set %1").arg(number), !setEdges_.at(s).empty());
        set.edges = form_.Pick(("edges" + number).toLatin1().constData(), form_.Tr("Edges of set %1:").arg(number),
                               form_.Tr("Select the edges with this radius"), {FeatureForm::Kind::Edge}, true, true);
        form_.Fill(set.edges, FeatureForm::Kind::Edge, form_.start_.targetBodyId, setEdges_.at(s));
        set.edges->optional = false; // It only leaves the current selection to the first set.
        auto* own = form_.Positive(param::kSetRadius.at(s), ("setRadius" + number).toLatin1().constData(),
                                   form_.Tr("Radius of set %1:").arg(number), 4.0);
        form_.ArrowAtEdge(("setRadius" + number).toLatin1().constData(), own, set.edges);
        set.radius = own;
    }
    for (auto* field : {first_, middle_, second_}) {
        field->optional = false;
        field->goesOn = true;
    }
}

bool FilletForm::IsVariable() {
    return kind_->currentIndex() == 0 && variable_->isChecked() && size_->currentIndex() == 0 && !smooth_->isChecked();
}

bool FilletForm::TakesAll() {
    return rounds_->isChecked() || fillets_->isChecked();
}

void FilletForm::OnInput() {
    const bool full = kind_->currentIndex() == 1;
    const bool hasSets = !full && sets_.front().used->isChecked();
    const bool isRadius = size_->currentIndex() == 0;
    edges_->optional = TakesAll();
    form_.panel_.SetShown(edges_->button, !full);
    form_.panel_.SetShown(body_->button, !full && TakesAll() && edges_->items.empty());
    for (const auto* field : {second_, middle_, first_}) { // The one that is shown last takes the next click.
        form_.panel_.SetShown(field->button, full);
    }
    for (QWidget* each : std::initializer_list<QWidget*>{radius_, rounds_, fillets_}) {
        form_.panel_.SetShown(each, !full);
    }
    form_.panel_.SetShown(size_, !full && !smooth_->isChecked());
    form_.panel_.SetShown(smooth_, !full && isRadius && !variable_->isChecked() && !hasSets);
    form_.panel_.SetShown(variable_, !full && isRadius && !smooth_->isChecked());
    form_.panel_.SetShown(end_, IsVariable());
    form_.panel_.SetShown(inside_, IsVariable());
    form_.panel_.SetShown(middleRadius_, IsVariable() && inside_->isChecked());
    form_.panel_.SetShown(place_, IsVariable() && inside_->isChecked());
    form_.panel_.SetShown(flipped_, IsVariable());
    bool isOpen = !full && !smooth_->isChecked(); // A set can follow a set that is in use.
    for (const auto& set : sets_) {
        form_.panel_.SetShown(set.used, isOpen);
        isOpen = isOpen && set.used->isChecked();
        form_.panel_.SetShown(set.edges->button, isOpen);
        form_.panel_.SetShown(set.radius, isOpen);
    }
}

void FilletForm::ReadFillet(FeatureNode& f) {
    Drop(f, {param::kMiddleFaces, param::kSideFaces});
    if (kind_->currentIndex() == 1) {
        f.targetBodyId = middle_->BodyId();
        f.targetEdgeIds.clear();
        f.targetFaceIds.clear();
        for (const auto* field : {first_, middle_, second_}) {
            const auto ids = field->Ids(FeatureForm::Kind::Face);
            f.targetFaceIds.insert(f.targetFaceIds.end(), ids.begin(), ids.end());
        }
        f.parameters[param::kMiddleFaces] = static_cast<double>(middle_->items.size());
        f.parameters[param::kSideFaces] = static_cast<double>(second_->items.size());
        Drop(f, {param::kChord, param::kSmooth, param::kAllRounds, param::kAllFillets, param::kRadius});
    } else if (edges_->items.empty()) {
        f.targetBodyId = body_->BodyId();
    }
    if (size_->currentIndex() == 0 || smooth_->isChecked()) {
        Drop(f, {param::kChord});
    }
    for (const auto& [check, name] :
         {std::pair(smooth_, param::kSmooth), std::pair(rounds_, param::kAllRounds), std::pair(fillets_, param::kAllFillets)}) {
        if (!check->isChecked()) {
            Drop(f, {name});
        }
    }
    if (!IsVariable()) {
        Drop(f, {param::kRadius2, param::kFlipped});
    }
    if (!IsVariable() || !inside_->isChecked()) {
        Drop(f, {param::kMiddleRadius, param::kMiddleAt});
    }
    bool isOpen = kind_->currentIndex() == 0 && !smooth_->isChecked();
    for (std::size_t s = 0; s < sets_.size(); ++s) {
        const auto& set = sets_.at(s);
        isOpen = isOpen && set.used->isChecked();
        if (!isOpen) {
            Drop(f, {param::kSetEdges.at(s), param::kSetRadius.at(s)});
            continue;
        }
        const auto ids = set.edges->Ids(FeatureForm::Kind::Edge);
        f.targetEdgeIds.insert(f.targetEdgeIds.end(), ids.begin(), ids.end());
        f.parameters[param::kSetEdges.at(s)] = static_cast<double>(ids.size());
    }
}

void FeatureForm::Fillet() {
    (new FilletForm(*this))->Run();
}

} // namespace spark3d::ui::desktop
