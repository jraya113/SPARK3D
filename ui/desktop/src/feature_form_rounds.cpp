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

void FeatureForm::Fillet() {
    // The faces of a full round and the edges of further sets are parts of the same two lists.
    const bool wasFull = Whole(param::kMiddleFaces, 0) > 0;
    std::vector<std::string> otherSide;
    std::vector<std::string> between;
    std::vector<std::string> oneSide;
    if (wasFull) {
        otherSide = TakeLast(start_.targetFaceIds, Whole(param::kSideFaces, 0));
        between = TakeLast(start_.targetFaceIds, Whole(param::kMiddleFaces, 0));
        oneSide.swap(start_.targetFaceIds);
    }
    std::array<std::vector<std::string>, param::kSetEdges.size()> setEdges;
    for (std::size_t s = setEdges.size(); s-- > 0;) {
        setEdges.at(s) = TakeLast(start_.targetEdgeIds, Whole(param::kSetEdges.at(s), 0));
    }

    panel_.SetSection(ParameterDialog::Section::Input);
    auto* kind = panel_.AddChoice(QStringLiteral("filletKind"), Tr("Fillet:"), {Tr("Edges"), Tr("Full round: a face between two others")});
    kind->setCurrentIndex(wasFull ? 1 : 0);
    AsIcons(kind, {"fillet", "full-round"});
    auto* edges = RoundedEdges();
    auto* body = Pick("roundedBody", Tr("Body:"), Tr("Select the body with the edges"), {Kind::Body});
    if (!start_.targetBodyId.empty()) {
        Fill(body, Kind::Body, {}, {start_.targetBodyId});
    } else if (const auto bodies = workspace_.session_.ListBodies(); body->items.empty() && bodies.size() == 1) {
        Fill(body, Kind::Body, {}, {bodies.front().id});
    }
    auto* first = Pick("firstSide", Tr("One side:"), Tr("Select the face on one side"), {Kind::Face}, true, true);
    auto* middle = Pick("middleFace", Tr("Face to round:"), Tr("Select the face between both sides"), {Kind::Face}, true, true);
    auto* second = Pick("secondSide", Tr("Other side:"), Tr("Select the face on the other side"), {Kind::Face}, true, true);
    Fill(first, Kind::Face, start_.targetBodyId, oneSide);
    Fill(middle, Kind::Face, start_.targetBodyId, between);
    Fill(second, Kind::Face, start_.targetBodyId, otherSide);

    panel_.SetSection(ParameterDialog::Section::Behavior);
    auto* size = Choice(param::kChord, "size", Tr("Size:"), {Tr("Radius"), Tr("Width of the rounding")}, 0);
    auto* radius = Positive(param::kRadius, "radius", Tr("Radius or width:"), 2.0);
    ArrowAtEdge("radius", radius, edges);
    auto* smooth = Check(param::kSmooth, "smooth", Tr("Smooth curvature (G2)"));
    smooth->setToolTip(Tr("The rounding goes on evenly from the faces beside it, so that reflections run over it without a step"));
    auto* variable = panel_.AddCheck(QStringLiteral("variable"), Tr("Change the radius along the edge"),
                                     Value(param::kRadius2, 0.0) > 0.0 || Value(param::kMiddleRadius, 0.0) > 0.0);
    auto* end = Positive(param::kRadius2, "radius2", Tr("Radius at the end:"), IsNew() ? 4.0 : Value(param::kRadius, 4.0));
    auto* inside = panel_.AddCheck(QStringLiteral("between"), Tr("Another radius in between"), Value(param::kMiddleRadius, 0.0) > 0.0);
    auto* middleRadius = Positive(param::kMiddleRadius, "middleRadius", Tr("Radius in between:"), 3.0);
    auto* place = Number(param::kMiddleAt, "middleAt", Tr("Its place, in % of the edge:"), Unit::Ratio, 50.0, 1.0, 99.0);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Start at the other end"));
    auto* rounds = Check(param::kAllRounds, "allRounds", Tr("All rounds: every outer edge of the body"));
    auto* fillets = Check(param::kAllFillets, "allFillets", Tr("All fillets: every inner corner of the body"));

    struct Set {
        QCheckBox* used = nullptr;
        PickField* edges = nullptr;
        QWidget* radius = nullptr;
    };
    std::array<Set, param::kSetEdges.size()> sets;
    for (std::size_t s = 0; s < sets.size(); ++s) {
        const QString number = QString::number(s + 2);
        auto& set = sets.at(s);
        set.used = panel_.AddCheck(QStringLiteral("set") + number, Tr("Add edge set %1").arg(number), !setEdges.at(s).empty());
        set.edges = Pick(("edges" + number).toLatin1().constData(), Tr("Edges of set %1:").arg(number),
                         Tr("Select the edges with this radius"), {Kind::Edge}, true, true);
        Fill(set.edges, Kind::Edge, start_.targetBodyId, setEdges.at(s));
        set.edges->optional = false; // It only leaves the current selection to the first set.
        auto* own = Positive(param::kSetRadius.at(s), ("setRadius" + number).toLatin1().constData(), Tr("Radius of set %1:").arg(number), 4.0);
        ArrowAtEdge(("setRadius" + number).toLatin1().constData(), own, set.edges);
        set.radius = own;
    }
    for (auto* field : {first, middle, second}) {
        field->optional = false;
        field->goesOn = true;
    }

    const auto isVariable = [=]() {
        return kind->currentIndex() == 0 && variable->isChecked() && size->currentIndex() == 0 && !smooth->isChecked();
    };
    const auto takesAll = [=]() { return rounds->isChecked() || fillets->isChecked(); };
    OnChange([=, this]() {
        const bool full = kind->currentIndex() == 1;
        const bool hasSets = !full && sets.front().used->isChecked();
        const bool isRadius = size->currentIndex() == 0;
        edges->optional = takesAll();
        panel_.SetShown(edges->button, !full);
        panel_.SetShown(body->button, !full && takesAll() && edges->items.empty());
        for (const auto* field : {second, middle, first}) { // The one that is shown last takes the next click.
            panel_.SetShown(field->button, full);
        }
        for (QWidget* each : std::initializer_list<QWidget*>{radius, rounds, fillets}) {
            panel_.SetShown(each, !full);
        }
        panel_.SetShown(size, !full && !smooth->isChecked());
        panel_.SetShown(smooth, !full && isRadius && !variable->isChecked() && !hasSets);
        panel_.SetShown(variable, !full && isRadius && !smooth->isChecked());
        panel_.SetShown(end, isVariable());
        panel_.SetShown(inside, isVariable());
        panel_.SetShown(middleRadius, isVariable() && inside->isChecked());
        panel_.SetShown(place, isVariable() && inside->isChecked());
        panel_.SetShown(flipped, isVariable());
        bool isOpen = !full && !smooth->isChecked(); // A set can follow a set that is in use.
        for (const auto& set : sets) {
            panel_.SetShown(set.used, isOpen);
            isOpen = isOpen && set.used->isChecked();
            panel_.SetShown(set.edges->button, isOpen);
            panel_.SetShown(set.radius, isOpen);
        }
    });
    OnRead([=](FeatureNode& f) {
        Drop(f, {param::kMiddleFaces, param::kSideFaces});
        if (kind->currentIndex() == 1) {
            f.targetBodyId = middle->BodyId();
            f.targetEdgeIds.clear();
            f.targetFaceIds.clear();
            for (const auto* field : {first, middle, second}) {
                const auto ids = field->Ids(Kind::Face);
                f.targetFaceIds.insert(f.targetFaceIds.end(), ids.begin(), ids.end());
            }
            f.parameters[param::kMiddleFaces] = static_cast<double>(middle->items.size());
            f.parameters[param::kSideFaces] = static_cast<double>(second->items.size());
            Drop(f, {param::kChord, param::kSmooth, param::kAllRounds, param::kAllFillets, param::kRadius});
        } else if (edges->items.empty()) {
            f.targetBodyId = body->BodyId();
        }
        if (size->currentIndex() == 0 || smooth->isChecked()) {
            Drop(f, {param::kChord});
        }
        for (const auto& [check, name] : {std::pair(smooth, param::kSmooth), std::pair(rounds, param::kAllRounds), std::pair(fillets, param::kAllFillets)}) {
            if (!check->isChecked()) {
                Drop(f, {name});
            }
        }
        if (!isVariable()) {
            Drop(f, {param::kRadius2, param::kFlipped});
        }
        if (!isVariable() || !inside->isChecked()) {
            Drop(f, {param::kMiddleRadius, param::kMiddleAt});
        }
        bool isOpen = kind->currentIndex() == 0 && !smooth->isChecked();
        for (std::size_t s = 0; s < sets.size(); ++s) {
            const auto& set = sets.at(s);
            isOpen = isOpen && set.used->isChecked();
            if (!isOpen) {
                Drop(f, {param::kSetEdges.at(s), param::kSetRadius.at(s)});
                continue;
            }
            const auto ids = set.edges->Ids(Kind::Edge);
            f.targetEdgeIds.insert(f.targetEdgeIds.end(), ids.begin(), ids.end());
            f.parameters[param::kSetEdges.at(s)] = static_cast<double>(ids.size());
        }
    });
}

} // namespace spark3d::ui::desktop
