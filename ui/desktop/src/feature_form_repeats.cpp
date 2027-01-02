// The questions of a form about repeats, planes, axes and directions.
#include "feature_form.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QListWidget>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

namespace {

/// True for features that change a body by adding or removing a shape, which can be done again.
bool CanRepeat(const FeatureNode& f) {
    using document::FeatureType;
    switch (f.type) {
    case FeatureType::ExtrudeSketch:
    case FeatureType::RevolveSketch:
    case FeatureType::SweepSketch:
    case FeatureType::LoftSketch:
    case FeatureType::Coil:
    case FeatureType::RibSketch:
    case FeatureType::Emboss:
    case FeatureType::SheetMetalFlange:
    case FeatureType::SheetMetalHem:
    case FeatureType::SheetMetalFace:
    case FeatureType::SheetMetalRip:
    case FeatureType::SheetMetalCut:
    case FeatureType::SheetMetalPunch:
    case FeatureType::Slot:
    case FeatureType::Fillet:
    case FeatureType::Chamfer:
    case FeatureType::Hole: return !f.targetBodyId.empty();
    case FeatureType::Thread: return f.parameters.contains(param::kModeled) && f.parameters.at(param::kModeled) != 0.0;
    case FeatureType::PatternRectangular:
    case FeatureType::PatternCircular:
    case FeatureType::PatternSketch:
    case FeatureType::PatternPath:
    case FeatureType::Mirror: return !f.referenceFeatureIds.empty();
    default: return false;
    }
}

} // namespace

// --- Patterns ---

PickField* FeatureForm::RepeatInputs() {
    // A pattern that starts from a selected hole most likely repeats that hole.
    QString wanted = workspace_.FocusedFeature();
    if (IsNew() && wanted.isEmpty() && (offered_.kind == Kind::Face || offered_.kind == Kind::Edge)) {
        wanted = workspace_.FeatureOfSelection();
    }
    auto* body = IsNew() ? TargetBodies(Tr("Select the bodies to repeat")) : TargetBody(Tr("Select a body"));
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* what = panel_.AddChoice(QStringLiteral("repeat"), Tr("Repeat:"), {Tr("The whole body"), Tr("Chosen features")});
    auto* list = panel_.AddList(QStringLiteral("features"), Tr("Features:"), false);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    auto listed = std::make_shared<std::string>();
    const auto chosen = [list]() {
        std::vector<std::string> ids;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked) {
                ids.push_back(list->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
        return ids;
    };
    const auto fill = [this, body, list, listed](const std::vector<std::string>& checked) {
        *listed = body->BodyId();
        list->clear();
        for (const auto& f : workspace_.session_.ListFeatures()) {
            if (!document::IsActive(f) || f.targetBodyId != *listed || !CanRepeat(f)) {
                continue;
            }
            auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name));
            item->setData(Qt::UserRole, QString::fromStdString(f.id));
            item->setCheckState(std::find(checked.begin(), checked.end(), f.id) != checked.end() ? Qt::Checked : Qt::Unchecked);
            list->addItem(item);
        }
    };
    fill(IsNew() ? std::vector<std::string>{wanted.toStdString()} : start_.referenceFeatureIds);
    what->setCurrentIndex(chosen().empty() ? 0 : 1);
    OnChange([this, body, what, list, listed, fill]() {
        if (*listed != body->BodyId()) {
            fill({});
        }
        panel_.SetShown(list, what->currentIndex() == 1);
    });
    OnRead([this, body, what, chosen](FeatureNode& f) {
        f.referenceFeatureIds = what->currentIndex() == 1 ? chosen() : std::vector<std::string>{};
        alsoFor_.clear();
        if (const auto bodies = body->Ids(Kind::Body); IsNew() && what->currentIndex() == 0 && bodies.size() > 1) {
            f.targetBodyId = bodies.front(); // The rest get the same step.
            alsoFor_.assign(bodies.begin() + 1, bodies.end());
        }
    });
    return body;
}

QComboBox* FeatureForm::PlaneInputs(const QString& label, int fallback, bool sketches) {
    auto* plane = panel_.AddChoice(QStringLiteral("plane"), label, {Tr("YZ Plane"), Tr("XZ Plane"), Tr("XY Plane")});
    workspace_.AddReferences(plane, FeatureType::WorkPlane);
    if (sketches) {
        workspace_.AddReferences(plane, FeatureType::Sketch);
    }
    plane->addItem(Tr("A flat face"));
    const int onFace = plane->count() - 1;
    auto* face = ToolFace("planeFace", Tr("Plane face:"), Tr("Select a flat face"));
    if (!start_.toolFaceId.empty() || !face->items.empty()) {
        plane->setCurrentIndex(onFace);
    } else if (!start_.referenceFeatureId.empty()) {
        plane->setCurrentIndex(plane->findData(QString::fromStdString(start_.referenceFeatureId)));
    } else {
        plane->setCurrentIndex(Whole(param::kPlane, fallback));
    }
    OnChange([this, plane, face, onFace]() { panel_.SetShown(face->button, plane->currentIndex() == onFace); });
    OnRead([plane](FeatureNode& f) {
        f.referenceFeatureId = plane->currentData().toString().toStdString();
        if (plane->currentIndex() < 3) {
            f.parameters[param::kPlane] = plane->currentIndex();
        } else {
            f.parameters.erase(param::kPlane);
        }
    });
    return plane;
}

QComboBox* FeatureForm::AxisInputs(const char* name, const QString& label, bool workAxes) {
    auto* axis = panel_.AddChoice(QString::fromLatin1(name), label, {Tr("X Axis"), Tr("Y Axis"), Tr("Z Axis")});
    if (!workAxes) {
        axis->setCurrentIndex(Whole(param::kAxis, 2));
        OnRead([axis](FeatureNode& f) { f.parameters[param::kAxis] = axis->currentIndex(); });
        return axis;
    }
    workspace_.AddReferences(axis, FeatureType::WorkAxis);
    axis->addItem(Tr("The axis of a round face"));
    const int onFace = axis->count() - 1;
    auto* face = ToolFace("axisFace", Tr("Axis face:"), Tr("Select a round face"));
    if (!start_.toolFaceId.empty() || !face->items.empty()) {
        axis->setCurrentIndex(onFace);
    } else if (!start_.referenceFeatureId.empty()) {
        axis->setCurrentIndex(axis->findData(QString::fromStdString(start_.referenceFeatureId)));
    } else {
        axis->setCurrentIndex(Whole(param::kAxis, 2));
    }
    OnChange([this, axis, face, onFace]() { panel_.SetShown(face->button, axis->currentIndex() == onFace); });
    OnRead([axis](FeatureNode& f) {
        f.referenceFeatureId = axis->currentData().toString().toStdString();
        if (axis->currentIndex() < 3) {
            f.parameters[param::kAxis] = axis->currentIndex();
        } else {
            f.parameters.erase(param::kAxis);
        }
    });
    return axis;
}

void FeatureForm::DirectionInputs(int which, int fallbackCount) {
    const bool first = which == 0;
    const char* axisName = first ? param::kAxis : param::kAxis2;
    const auto index = static_cast<std::size_t>(which);
    auto* axis = panel_.AddChoice(QString::fromLatin1(axisName), first ? Tr("1st direction:") : Tr("2nd direction:"),
                                  {Tr("X Axis"), Tr("Y Axis"), Tr("Z Axis"), Tr("Along an edge")});
    auto* edge = Pick(first ? "edge1" : "edge2", first ? Tr("1st edge:") : Tr("2nd edge:"), Tr("Select a straight edge"), {Kind::Edge});
    if (index < start_.targetEdgeIds.size() && !start_.targetEdgeIds[index].empty()) {
        Fill(edge, Kind::Edge, start_.targetBodyId, {start_.targetEdgeIds[index]});
        axis->setCurrentIndex(3);
    } else {
        axis->setCurrentIndex(edge->items.empty() ? Whole(axisName, which) : 3);
    }
    Count(first ? param::kCountX : param::kCountY, first ? "countX" : "countY", Tr("Count:"), fallbackCount);
    Length(first ? param::kSpacingX : param::kSpacingY, first ? "spacingX" : "spacingY", Tr("Distance:"), 50.0);
    AsIcons(Choice(first ? param::kTotal : param::kTotal2, first ? "total" : "total2", Tr("Distance is:"), {Tr("From one copy to the next"), Tr("Over the whole row")}, 0),
            {"spacing-each", "spacing-total"});
    Check(first ? param::kBothSides : param::kBothSides2, first ? "bothSides" : "bothSides2", Tr("To both sides of the original"));
    OnChange([this, axis, edge]() { panel_.SetShown(edge->button, axis->currentIndex() == 3); });
    OnRead([axis, edge, axisName, index](FeatureNode& f) {
        f.targetEdgeIds.resize(2);
        f.targetEdgeIds[index] = edge->shown ? edge->FirstId() : std::string();
        if (axis->currentIndex() < 3) {
            f.parameters[axisName] = axis->currentIndex();
        } else {
            f.parameters.erase(axisName);
        }
    });
}

void FeatureForm::SkipInputs(std::function<std::vector<std::pair<int, QString>>()> copies) {
    constexpr std::size_t kMostRows = 500; // More would take long to fill in, and nobody reads them.
    auto* some = panel_.AddCheck(QStringLiteral("leaveOut"), Tr("Leave out single copies"), !start_.skippedCopies.empty());
    auto* list = panel_.AddList(QStringLiteral("copies"), Tr("Copies to make:"), false);
    auto skipped = std::make_shared<std::vector<int>>(start_.skippedCopies); // Also of copies that are not there now
    OnChange([=, this]() {
        for (int i = 0; i < list->count(); ++i) {
            const int number = list->item(i)->data(Qt::UserRole).toInt();
            std::erase(*skipped, number);
            if (list->item(i)->checkState() != Qt::Checked) {
                skipped->push_back(number);
            }
        }
        auto wanted = some->isChecked() ? copies() : std::vector<std::pair<int, QString>>();
        if (wanted.size() > kMostRows) {
            wanted.resize(kMostRows);
        }
        bool same = wanted.size() == static_cast<std::size_t>(list->count());
        for (std::size_t i = 0; same && i < wanted.size(); ++i) {
            same = list->item(static_cast<int>(i))->data(Qt::UserRole).toInt() == wanted[i].first;
        }
        if (!same && some->isChecked()) {
            list->clear();
            for (const auto& [number, name] : wanted) {
                auto* item = new QListWidgetItem(name);
                item->setData(Qt::UserRole, number);
                const bool isOut = std::find(skipped->begin(), skipped->end(), number) != skipped->end();
                item->setCheckState(isOut ? Qt::Unchecked : Qt::Checked);
                list->addItem(item);
            }
        }
        panel_.SetShown(list, some->isChecked());
    });
    OnRead([some, skipped](FeatureNode& f) {
        f.skippedCopies = some->isChecked() ? *skipped : std::vector<int>();
        std::sort(f.skippedCopies.begin(), f.skippedCopies.end());
    });
}

void FeatureForm::SkipInputs(const ValueBox* count) {
    SkipInputs([this, count]() {
        std::vector<std::pair<int, QString>> copies;
        for (int i = 1; i < static_cast<int>(std::lround(count->value())); ++i) {
            copies.push_back({document::PatternCopy(i), Tr("Copy %1").arg(i)});
        }
        return copies;
    });
}

void FeatureForm::RowsInputs() {
RepeatInputs();
    DirectionInputs(0, 3);
    DirectionInputs(1, IsNew() ? 2 : 1);
    SkipInputs([this]() {
        const auto count = [this](const char* name) {
            const auto* box = panel_.findChild<ValueBox*>(QString::fromLatin1(name));
            return static_cast<int>(std::lround(box->value()));
        };
        const int columns = count("countX");
        const int rows = count("countY");
        std::vector<std::pair<int, QString>> copies;
        for (int row = 0; row < rows; ++row) {
            for (int column = row == 0 ? 1 : 0; column < columns; ++column) {
                copies.push_back({document::PatternCopy(column, row),
                                  rows == 1 ? Tr("Copy %1").arg(column)
                                            : Tr("Place %1 in row %2").arg(column + 1).arg(row + 1)});
            }
        }
        return copies;
    });
}

void FeatureForm::CircleInputs() {
    RepeatInputs();
    AxisInputs("axis", Tr("Around:"), true);
    const auto* count = Count(param::kCount, "count", Tr("Count:"), 6);
    Angle(param::kAngleDeg, "angle", Tr("Angle:"), 360.0);
    AsIcons(Choice(param::kTotal, "total", Tr("Angle is:"), {Tr("From one copy to the next"), Tr("Over all copies")}, 1),
            {"spacing-each", "spacing-total"});
    Check(param::kBothSides, "bothSides", Tr("To both sides of the original"));
    SkipInputs(count);
}

void FeatureForm::PointsInputs() {
    RepeatInputs();
    auto* sketch = Profile(Shape::Points);
    sketch->setToolTip(Tr("The first point stands for the original, and each other one gets a copy"));
    SkipInputs([this, sketch]() {
        const auto chosen = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        const std::size_t points = chosen && chosen->sketch ? document::LoosePointsOf(*chosen->sketch).size() : 0;
        std::vector<std::pair<int, QString>> copies;
        for (int i = 1; i < static_cast<int>(points); ++i) {
            copies.push_back({document::PatternCopy(i), Tr("Copy %1").arg(i)});
        }
        return copies;
    });
}

void FeatureForm::ListPatternsInParts(QComboBox* pattern) {
    const auto features = workspace_.session_.ListFeatures();
    for (const auto& f : features) {
        if (f.type != document::FeatureType::Component || !f.component || !document::IsActive(f)) {
            continue;
        }
        for (const auto& each : f.component->patterns) {
            pattern->addItem(Tr("%1 of %2").arg(QString::fromStdString(each.name), QString::fromStdString(f.name)),
                             QStringList{QString::fromStdString(f.outputBodyId), QString::fromStdString(each.id), QString::number(each.places.size())});
            if (f.outputBodyId == start_.toolBodyId && each.id == start_.sourceId) {
                pattern->setCurrentIndex(pattern->count() - 1);
            }
        }
    }
}

void FeatureForm::PickFollowedPart(QComboBox* pattern) {
    // A click on the other part takes its pattern. The list is there for parts with more than one.
    auto* holder = Pick("patternPart", Tr("Pattern in:"), Tr("Click the part whose pattern it follows"), {Kind::Body});
    const auto partNow = [pattern]() { return pattern->currentData().toStringList().value(0).toStdString(); };
    Fill(holder, Kind::Body, {}, {partNow()}); // So the parts stay the ones to click, until someone clicks this field.
    OnChange([this, pattern, holder, partNow]() {
        if (holder->items.empty() || holder->BodyId() == partNow()) {
            return;
        }
        for (int i = 0; i < pattern->count(); ++i) {
            if (pattern->itemData(i).toStringList().value(0).toStdString() == holder->BodyId()) {
                pattern->setCurrentIndex(i);
                return;
            }
        }
        workspace_.Refuse(Tr("%1 has no pattern inside.").arg(workspace_.NameOfPart(holder->BodyId())));
        holder->items.clear();
        Fill(holder, Kind::Body, {}, {partNow()});
    });
    QObject::connect(pattern, &QComboBox::activated, &panel_, [this, holder, partNow]() {
        holder->items.clear();
        Fill(holder, Kind::Body, {}, {partNow()});
    });
}

bool FeatureForm::FollowInputs() {
    PickField wanted;
    wanted.request = Tr("Select the part to repeat");
    wanted.kinds = {Kind::Body};
    if (IsNew()) {
        wanted.request = Tr("Select the parts to repeat");
        wanted.many = wanted.manyBodies = true;
        std::ranges::copy_if(offeredItems_, std::back_inserter(wanted.items), [](const auto& item) { return item.kind == Kind::Body; });
        if (wanted.items.empty() && offered_.kind != Kind::None && !offered_.bodyId.empty()) {
            wanted.items = {{Kind::Body, offered_.bodyId, {}, -1, offered_.bodyId}}; // The part of the selected face or edge
        }
        offered_ = {};
    }
    auto* parts = panel_.AddPickField(QStringLiteral("targetBody"), Tr("Parts:"), std::move(wanted));
    if (!IsNew()) {
        Fill(parts, Kind::Body, {}, {start_.targetBodyId});
    }
    auto* pattern = panel_.AddChoice(QStringLiteral("pattern"), Tr("Follows:"), {});
    ListPatternsInParts(pattern);
    if (pattern->count() == 0) {
        workspace_.Refuse(Tr("No placed part has a pattern inside. Open a part and add one, such as a circular pattern or a mirror of a hole."));
        return false;
    }
    PickFollowedPart(pattern);
    OnRead([this, parts, pattern](FeatureNode& f) {
        const auto chosen = pattern->currentData().toStringList();
        f.toolBodyId = chosen.value(0).toStdString();
        f.sourceId = chosen.value(1).toStdString();
        auto repeated = parts->Ids(Kind::Body);
        if (repeated.size() > 1) {
            std::erase(repeated, f.toolBodyId); // Selected along with the others
        }
        f.targetBodyId = repeated.empty() ? std::string() : repeated.front();
        alsoFor_.assign(repeated.begin() + (repeated.empty() ? 0 : 1), repeated.end());
    });
    auto* at = Count(param::kCopyNumber, "copyNumber", Tr("The part is at place:"), 1);
    at->setToolTip(Tr("Place 1 is the first one of the pattern. Change it when the part sits at another one"));
    SkipInputs([this, pattern]() {
        std::vector<std::pair<int, QString>> copies;
        for (int i = 1; i <= pattern->currentData().toStringList().value(2).toInt(); ++i) {
            copies.push_back({document::PatternCopy(i), Tr("Copy %1").arg(i)});
        }
        return copies;
    });
    return true;
}

void FeatureForm::PathInputs() {
    RepeatInputs();
    auto* path = SketchChoice("sketch", Tr("Sketch:"), Shape::Open, start_.referenceFeatureId, true);
    path->setToolTip(Tr("The start of the path stands for the original"));
    OnRead([path](FeatureNode& f) { f.referenceFeatureId = path->currentData().toString().toStdString(); });
    const auto* count = Count(param::kCount, "count", Tr("Count:"), 6);
    Length(param::kSpacing, "spacing", Tr("Spacing (0 spreads them):"), 0.0, 0.0);
    Check(param::kParallel, "parallel", Tr("Keep the direction of the original"));
    SkipInputs(count);
}

} // namespace spark3d::ui::desktop
