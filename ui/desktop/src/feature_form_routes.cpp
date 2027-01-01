// The inputs of pipes and cable harnesses, and the lines that they and frames follow.
#include "feature_form.hpp"
#include "harness_dialog.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/generators/routes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

namespace {

/// True when a route can follow every curve of the sketch.
bool IsSkeleton(const document::SketchData& sketch) {
    bool any = false;
    for (const auto& curve : sketch.curves) {
        if (curve.construction) {
            continue;
        }
        if (curve.kind != kernel::SketchCurveKind::Line && curve.kind != kernel::SketchCurveKind::Arc) {
            return false;
        }
        any = true;
    }
    return any;
}

/// The same for a 3D sketch. A spline is no line or arc.
bool IsSkeleton(const kernel::Shape& curves) {
    const auto edges = kernel::KernelAdapter::EnumerateEdges(curves);
    return !edges.empty() && std::ranges::all_of(edges, [](const auto& edge) {
        return edge.curveType == kernel::EdgeCurveType::Line ||
               (edge.curveType == kernel::EdgeCurveType::Circle && !edge.closed);
    });
}

/// The three coordinates of a point, in the unit of the document
QString PlaceText(const kernel::Vec3& at, document::LengthUnit unit) {
    const double inUnit = document::MillimetersIn(unit);
    const int digits = unit == document::LengthUnit::Inch ? 2 : 1;
    return QStringLiteral("%1, %2, %3").arg(at.x / inUnit, 0, 'f', digits).arg(at.y / inUnit, 0, 'f', digits).arg(at.z / inUnit, 0, 'f', digits);
}

} // namespace

namespace {

bool Usable(const FeatureNode& f) {
    return document::IsActive(f) && ((f.type == document::FeatureType::Sketch && f.sketch && IsSkeleton(*f.sketch)) ||
                                     (f.type == document::FeatureType::Sketch3D && IsSkeleton(f.curves)));
}

} // namespace

void FeatureForm::AskRouteSource(bool connects, QComboBox* source, PickField*& places) {
    if (connects) {
        source->addItem(Tr("From one part to another"));
        PickField field;
        field.request = Tr("Select the round edges or flat faces that the route connects");
        field.kinds = {Kind::Face, Kind::Edge};
        field.many = field.manyBodies = field.mixed = true;
        const bool twoBodies = std::any_of(offeredItems_.begin(), offeredItems_.end(), [&](const auto& item) {
            return item.bodyId != offeredItems_.front().bodyId;
        });
        if (IsNew() && (offered_.kind == Kind::Face || twoBodies)) {
            std::copy_if(offeredItems_.begin(), offeredItems_.end(), std::back_inserter(field.items),
                         [&](const auto& item) { return field.Takes(item.kind); });
            offered_ = {};
        }
        places = panel_.AddPickField(QStringLiteral("places"), Tr("Places:"), std::move(field));
        for (const auto& id : start_.targetFaceIds) {
            Fill(places, id.find("/edge/") == std::string::npos ? Kind::Face : Kind::Edge, document::BodyOfItem(id), {id});
        }
    }
}

void FeatureForm::AddRouteSketches(const std::vector<document::FeatureNode>& features, const std::string& newest, QListWidget* sketches) {
    for (const auto& f : features) {
        const bool used = std::find(start_.referenceFeatureIds.begin(), start_.referenceFeatureIds.end(), f.id) !=
                          start_.referenceFeatureIds.end();
        if (!Usable(f) && !used) {
            continue;
        }
        auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name));
        item->setData(Qt::UserRole, QString::fromStdString(f.id));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(used || (IsNew() && f.id == newest) ? Qt::Checked : Qt::Unchecked);
        sketches->addItem(item);
    }
}

void FeatureForm::RouteInputs() {
    panel_.SetSection(ParameterDialog::Section::Input);
    enum Source { Sketches,
                  Edges,
                  Places };
    const bool connects = start_.type != FeatureType::Frame;
    auto* source = panel_.AddChoice(QStringLiteral("source"), Tr("Along:"), {Tr("Lines of sketches"), Tr("Edges of a body")});
    PickField* places = nullptr;
    AskRouteSource(connects, source, places);
    auto* sketches = panel_.AddList(QStringLiteral("sketches"), Tr("Sketches:"), false);
    auto* edges = Pick("frameEdges", Tr("Edges:"), Tr("Select straight edges or arcs of one body"), {Kind::Edge}, true);
    Fill(edges, Kind::Edge, start_.toolBodyId, start_.targetEdgeIds);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    std::string newest = workspace_.lastSketchId_;
    const auto features = workspace_.session_.ListFeatures();
    if (std::none_of(features.begin(), features.end(), [&](const auto& f) { return Usable(f) && f.id == newest; })) {
        for (const auto& f : features) {
            newest = Usable(f) ? f.id : newest;
        }
    }
    AddRouteSketches(features, newest, sketches);
    const bool several = connects && workspace_.session_.ListBodies().size() > 1;
    source->setCurrentIndex(places && !places->items.empty()                 ? Places
                            : !edges->items.empty()                          ? Edges
                            : sketches->count() > 0                          ? Sketches
                            : several                                        ? Places
                                                                             : Edges);
    // Between parts, a sketch is only for routes that have to go a certain way.
    const auto unchecked = [this, sketches, newest](bool all) {
        for (int i = 0; IsNew() && i < sketches->count(); ++i) {
            const bool isNewest = sketches->item(i)->data(Qt::UserRole).toString().toStdString() == newest;
            sketches->item(i)->setCheckState(!all && isNewest ? Qt::Checked : Qt::Unchecked);
        }
    };
    if (source->currentIndex() == Places) {
        unchecked(true);
    }
    connect(source, &QComboBox::currentIndexChanged, sketches, [unchecked](int index) { unchecked(index == Places); });
    if (connects) {
        auto* style = Choice(param::kRouteStyle, "routeStyle", Tr("Way:"), {Tr("Along the axes"), Tr("Straight across")}, 0);
        auto* straight = Length(param::kStraightEnd, "straightEnd", Tr("Straight ends (0 is automatic):"), 0.0, 0.0);
        auto* insertion = Length(param::kInsertion, "insertion", Tr("Reach into the parts:"), 0.0, 0.0);
        OnChange([=, this]() {
            const bool shown = source->currentIndex() == Places;
            panel_.SetShown(style, shown);
            panel_.SetShown(straight, shown);
            panel_.SetShown(insertion, shown);
        });
    }
    OnRead([source, sketches, edges, places](FeatureNode& f) {
        f.referenceFeatureIds.clear();
        f.targetEdgeIds.clear();
        f.targetFaceIds.clear();
        f.toolBodyId.clear();
        if (places && source->currentIndex() == Places) {
            for (const auto& item : places->items) {
                f.targetFaceIds.push_back(item.subId);
            }
        }
        if (source->currentIndex() == Edges) {
            f.toolBodyId = edges->BodyId();
            f.targetEdgeIds = edges->Ids(Kind::Edge);
            return;
        }
        for (int i = 0; i < sketches->count(); ++i) {
            if (sketches->item(i)->checkState() == Qt::Checked) {
                f.referenceFeatureIds.push_back(sketches->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
    });
    OnChange([=, this]() {
        const bool alongEdges = source->currentIndex() == Edges;
        panel_.SetShown(sketches, !alongEdges && sketches->count() > 0);
        if (places) {
            panel_.SetShown(places->button, source->currentIndex() == Places);
        }
        panel_.SetShown(edges->button, alongEdges);
    });
}

void FeatureForm::Pipe() {
    using document::PipeKind;
    RouteInputs();
    auto* kind = Choice(param::kKind, "kind", Tr("Kind:"),
                        {Tr("Bent tube"), Tr("Welded pipe, EN 10220"), Tr("Welded pipe, ASME schedule 40"), Tr("Hose")}, 0);
    const auto standard = [kind]() {
        return kind->currentIndex() == static_cast<int>(PipeKind::Asme) ? generators::PipeStandard::AsmeSch40
                                                                        : generators::PipeStandard::En10220;
    };
    const auto isHose = [kind]() { return kind->currentIndex() == static_cast<int>(PipeKind::Hose); };
    const auto isWelded = [kind, isHose]() { return kind->currentIndex() != static_cast<int>(PipeKind::Tube) && !isHose(); };
    // Lists with the sizes of the standard. The branches also have an entry in front for the size of the pipe itself.
    const auto sizes = [this, kind, standard](const char* name, const char* object, const QString& label, int fallback, bool same) {
        auto* box = panel_.AddChoice(QString::fromLatin1(object), label, {});
        const auto list = [this, box, standard, same]() {
            const int before = box->currentIndex();
            box->clear();
            if (same) {
                box->addItem(Tr("Like the pipe"));
            }
            for (const auto& s : generators::PipeSizes(standard())) {
                box->addItem(QString::fromStdString(s.name));
            }
            box->setCurrentIndex(std::clamp(before, 0, box->count() - 1));
        };
        list();
        box->setCurrentIndex(std::clamp(Whole(name, fallback), 0, box->count() - 1));
        connect(kind, &QComboBox::currentIndexChanged, box, list);
        OnRead([box, name](FeatureNode& f) { f.parameters[name] = std::max(0, box->currentIndex()); });
        return box;
    };
    auto* size = sizes(param::kSize, "size", Tr("Size:"), 2, false);
    auto* outer = Positive(param::kOuterDiameter, "outerDiameter", Tr("Outer diameter:"), 20.0);
    auto* wall = Positive(param::kThickness, "thickness", Tr("Wall thickness:"), 2.0);
    auto* radius = Positive(param::kRadius, "radius", Tr("Bend radius, to the middle:"), 40.0);
    auto* length = Length(param::kLength, "length", Tr("Length of the hose (0 is the shortest):"), 0.0, 0.0);
    auto* sleeves = Check(param::kSleeves, "sleeves", Tr("Crimped sleeves at the ends"));
    auto* branch = sizes(param::kBranchSize, "branchSize", Tr("Size of branches:"), 0, true);
    // Pipes from before there were tees keep their branches as they are.
    auto* tees = Check(param::kTees, "tees", Tr("Tees where branches leave"), IsNew());
    auto* shortElbows = Check(param::kShortElbows, "shortElbows", Tr("Short elbows"));
    auto* ends = panel_.AddChoice(QStringLiteral("flanges"), Tr("Open ends:"), {Tr("Nothing"), Tr("Flanges"), Tr("Caps"), Tr("Reducers")});
    ends->setCurrentIndex(Whole(param::kFlanges, 0) != 0 ? 1 : std::array{0, 2, 3}.at(static_cast<std::size_t>(std::clamp(Whole(param::kPipeEnd, 0), 0, 2))));
    OnRead([ends](FeatureNode& f) {
        f.parameters[param::kFlanges] = ends->currentIndex() == 1 ? 1.0 : 0.0;
        f.parameters[param::kPipeEnd] = std::max(0, ends->currentIndex() - 1);
    });
    auto* reduced = sizes(param::kEndSize, "endSize", Tr("Reduce to:"), 1, false);
    auto* slope = Number(param::kSlope, "slope", Tr("Slope of level pipes, in %:"), Unit::Ratio, 0.0, 0.0, 50.0);
    auto* up = AxisInputs("up", Tr("Up is:"), false);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Drains to the start"));
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnChange([=, this]() {
        const bool hose = isHose();
        const bool welded = isWelded();
        const auto show = [this](std::initializer_list<QWidget*> boxes, bool shown) {
            for (QWidget* box : boxes) {
                panel_.SetShown(box, shown);
            }
        };
        show({outer, wall, radius}, !welded);
        show({length, sleeves}, hose);
        show({size, branch, tees, shortElbows, ends}, welded);
        show({reduced}, welded && ends->currentIndex() == 3);
        show({slope}, !hose);
        show({up}, hose ? length->value() > 0.0 : slope->value() > 0.0);
        show({flipped}, !hose && slope->value() > 0.0);
        if (hose) { // It finds its own way.
            show({panel_.findChild<QComboBox*>(QStringLiteral("routeStyle"))}, false);
        }
        const FeatureNode f = Read();
        const auto choice = document::PipeOf(f);
        const auto facts = document::DescribePipe(f, workspace_.session_);
        if (!choice || !facts) {
            note->clear(); // The preview says why.
            return;
        }
        const auto text = [this](double mm) { return viewport::LengthText(mm, panel_.Unit(), 1); };
        double total = 0.0;
        std::size_t bends = 0;
        for (const auto& run : facts.value.runs) {
            total += run.length;
            bends += run.bends.size();
        }
        if (hose) {
            note->setText(Tr("Hose to cut: %1. Its tightest bend has a radius of %2.")
                              .arg(text(total), facts.value.tightest > 1.0e6 ? Tr("more than %1").arg(text(1000.0)) : text(facts.value.tightest)));
        } else if (!welded) {
            note->setText(Tr("Tube to cut: %1. Pieces: %2, bends: %3. The Cut List describes the bends.")
                              .arg(text(total))
                              .arg(facts.value.runs.size())
                              .arg(bends));
        } else {
            note->setText(Tr("Pipe %1 x %2, %3 along the middle. Elbows: %4. Flanges follow EN 1092-1, PN 16, the other "
                             "fittings ASME B16.9.")
                              .arg(viewport::LengthText(choice.value.spec.outer, panel_.Unit()), viewport::LengthText(choice.value.spec.wall, panel_.Unit()), text(total))
                              .arg(bends));
        }
    });
}

/// The questions of a wire harness
class HarnessForm final : public QObject {
public:
    explicit HarnessForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    struct Row {
        QComboBox* from;
        QComboBox* to;
        QComboBox* area;
    };

    void AskWires();
    void AskEnds();
    void PlanPins(const std::shared_ptr<std::shared_ptr<const generators::HarnessPlan>>& plan);
    int Used();
    void ReadHarness(FeatureNode& f, const std::vector<Row>& rows, const std::shared_ptr<std::shared_ptr<const generators::HarnessPlan>>& plan);
    void OnInput();

    FeatureForm& form_;
    ValueBox* count_ = nullptr;
    QComboBox* shown_ = nullptr;
    QStringList areas_;
    std::vector<Row> rows_;
    QComboBox* end_ = nullptr;
    std::vector<QComboBox*> connectors_;
    ValueBox* pitch_ = nullptr;
    QPushButton* pins_ = nullptr;
    QLabel* note_ = nullptr;
    std::shared_ptr<std::shared_ptr<const generators::HarnessPlan>> plan_;
};

void HarnessForm::Run() {
    form_.RouteInputs();
    count_ = form_.Number(param::kCount, "count", form_.Tr("Wires:"), FeatureForm::Unit::Count, 1.0, 1.0, param::kMostWires);
    shown_ = form_.panel_.AddChoice(QStringLiteral("wire"), form_.Tr("Show wire:"), {});
    for (int i = 1; i <= param::kMostWires; ++i) {
        shown_->addItem(QString::number(i));
    }
    for (const auto& size : generators::WireSizes()) {
        areas_ << form_.Tr("%1 mm²").arg(size.area);
    }
    AskWires();
    AskEnds();
    QObject::connect(pins_, &QPushButton::clicked, &form_, [this, plan = plan_] { PlanPins(plan); });
    form_.OnRead([this, rows = rows_, plan = plan_](FeatureNode& f) { ReadHarness(f, rows, plan); });
    form_.OnChange([this] { OnInput(); });
}

void HarnessForm::AskWires() {
    for (int i = 0; i < param::kMostWires; ++i) {
        Row row{form_.panel_.AddChoice(QString::fromLatin1(param::kWireFrom[i]), form_.Tr("From:"), {}),
                form_.panel_.AddChoice(QString::fromLatin1(param::kWireTo[i]), form_.Tr("To:"), {}),
                form_.panel_.AddChoice(QString::fromLatin1(param::kWireArea[i]), form_.Tr("Copper area:"), areas_)};
        const double wanted = form_.Value(param::kWireArea[i], 0.5);
        const auto& sizes = generators::WireSizes();
        const auto nearest = std::min_element(sizes.begin(), sizes.end(), [&](const auto& a, const auto& b) {
            return std::abs(a.area - wanted) < std::abs(b.area - wanted);
        });
        row.area->setCurrentIndex(static_cast<int>(nearest - sizes.begin()));
        rows_.push_back(row);
    }
}

void HarnessForm::AskEnds() {
    form_.Length(param::kThickness, "sleeve", form_.Tr("Thickness of the sleeve:"), 0.5, 0.0, 50.0);
    form_.Number(param::kFactor, "bendFactor", form_.Tr("Bend radius / diameter:"), FeatureForm::Unit::Ratio, 4.0, 1.0, 50.0);
    form_.Length(param::kSlack, "slack", form_.Tr("Extra length of each wire:"), 0.0, 0.0);
    end_ = form_.panel_.AddChoice(QStringLiteral("end"), form_.Tr("Show end:"), {});
    for (const char* const name : param::kConnector) {
        connectors_.push_back(form_.Choice(name, name, form_.Tr("Connector:"),
                                           {form_.Tr("None"), form_.Tr("One row"), form_.Tr("Two rows"), form_.Tr("Round")}, 0));
    }
    pitch_ = form_.Length(param::kPitch, "pitch", form_.Tr("Distance of the contacts:"), 2.54, 0.5, 50.0);
    form_.OnRead([this, connectors = connectors_](FeatureNode& f) {
        for (int i = 0; i < param::kMostConnectors; ++i) { // Only the ones that are there go into the file.
            if (connectors[static_cast<std::size_t>(i)]->currentIndex() <= 0) {
                f.parameters.erase(param::kConnector[i]);
            }
        }
    });
    pins_ = form_.panel_.AddButton(QStringLiteral("wiresAndPins"), form_.Tr("Wires and Pins..."));
    pins_->setToolTip(form_.Tr("Gives the connectors names and pins, and says which pins each wire connects. Takes wire lists from spreadsheets"));
    note_ = form_.panel_.AddNote(QStringLiteral("facts"));
    plan_ = std::make_shared<std::shared_ptr<const generators::HarnessPlan>>(form_.start_.harness);
}

void HarnessForm::PlanPins(const std::shared_ptr<std::shared_ptr<const generators::HarnessPlan>>& plan) {
    const auto lines = document::RouteLines(form_.Read(), form_.workspace_.session_);
    if (!lines) {
        form_.workspace_.Refuse(QString::fromStdString(lines.error) + QLatin1Char('.'));
        return;
    }
    auto now = form_.Read();
    QStringList ends;
    for (const auto& at : generators::HarnessEnds(lines.value)) {
        ends << form_.Tr("End %1 (%2)").arg(ends.size() + 1).arg(PlaceText(at, form_.panel_.Unit()));
    }
    const auto lengthsOf = [&](const generators::HarnessPlan& wanted) {
        using Out = kernel::Result<std::vector<double>>;
        now.harness = std::make_shared<const generators::HarnessPlan>(wanted);
        const auto harness = generators::DescribeHarness(lines.value, document::HarnessOf(now));
        return harness ? Out::Success(harness.value.wireLengths) : Out::Failure(harness.error);
    };
    HarnessDialog dialog(*plan ? **plan : generators::PlanFor(document::HarnessOf(now), static_cast<int>(ends.size())), ends, lengthsOf,
                         form_.panel_.Unit(), !*plan, &form_.panel_);
    if (dialog.exec() == QDialog::Accepted) {
        *plan = std::make_shared<const generators::HarnessPlan>(dialog.Plan());
        form_.Changed();
    }
}

int HarnessForm::Used() {
    return std::clamp(static_cast<int>(std::lround(count_->value())), 1, param::kMostWires);
}

void HarnessForm::ReadHarness(FeatureNode& f, const std::vector<Row>& rows,
                              const std::shared_ptr<std::shared_ptr<const generators::HarnessPlan>>& plan) {
    f.harness = *plan;
    if (*plan) { // It says all of this.
        f.parameters.erase(param::kCount);
        f.formulas.erase(param::kCount);
        for (const char* const name : param::kConnector) {
            f.parameters.erase(name);
        }
    }
    for (int i = 0; i < param::kMostWires; ++i) {
        const auto& row = rows[static_cast<std::size_t>(i)];
        if (*plan || i >= Used()) { // Keeps wires that are not used out of the file.
            f.parameters.erase(param::kWireFrom[i]);
            f.parameters.erase(param::kWireTo[i]);
            f.parameters.erase(param::kWireArea[i]);
            continue;
        }
        if (row.from->count() > 0) { // Without lines there are no ends to choose from.
            f.parameters[param::kWireFrom[i]] = row.from->currentIndex();
            f.parameters[param::kWireTo[i]] = row.to->currentIndex();
        }
        const auto area = static_cast<std::size_t>(std::max(0, row.area->currentIndex()));
        f.parameters[param::kWireArea[i]] = generators::WireSizes()[area].area;
    }
}

void HarnessForm::OnInput() {
    const auto lines = document::RouteLines(form_.Read(), form_.workspace_.session_);
    QStringList ends;
    if (lines) {
        int number = 0;
        for (const auto& at : generators::HarnessEnds(lines.value)) {
            ends << form_.Tr("End %1 (%2)").arg(++number).arg(PlaceText(at, form_.panel_.Unit()));
        }
    }
    const int places = std::min(static_cast<int>(ends.size()), param::kMostConnectors);
    if (end_->count() != places) {
        const int before = std::max(0, end_->currentIndex());
        const QSignalBlocker quiet(end_);
        end_->clear();
        end_->addItems(ends.mid(0, places));
        end_->setCurrentIndex(std::min(before, places - 1));
    } else {
        for (int i = 0; i < places; ++i) {
            end_->setItemText(i, ends[i]);
        }
    }
    const bool simple = !*plan_;
    form_.panel_.SetShown(count_, simple);
    form_.panel_.SetShown(shown_, simple);
    form_.panel_.SetShown(end_, simple && places > 0);
    bool any = false;
    for (int i = 0; i < param::kMostConnectors; ++i) {
        auto* box = connectors_[static_cast<std::size_t>(i)];
        form_.panel_.SetShown(box, simple && places > 0 && i == end_->currentIndex());
        any = any || box->currentIndex() > 0;
    }
    if (*plan_) {
        any = std::ranges::any_of((*plan_)->connectors, [](const auto& c) { return c.kind != generators::ConnectorKind::None; });
    }
    form_.panel_.SetShown(pitch_, any);
    if (shown_->currentIndex() >= Used()) {
        shown_->setCurrentIndex(Used() - 1);
    }
    for (int i = 0; i < param::kMostWires; ++i) {
        const auto& row = rows_[static_cast<std::size_t>(i)];
        for (const auto& [box, name, fallback] :
             {std::tuple{row.from, param::kWireFrom[i], 0}, std::tuple{row.to, param::kWireTo[i], 1}}) {
            bool same = box->count() == ends.size();
            for (int k = 0; same && k < box->count(); ++k) {
                same = box->itemText(k) == ends[k];
            }
            if (!same) {
                const int before = box->count() > 0 ? box->currentIndex() : form_.Whole(name, fallback);
                box->clear();
                box->addItems(ends);
                box->setCurrentIndex(std::clamp(before, 0, std::max(0, static_cast<int>(ends.size()) - 1)));
            }
            form_.panel_.SetShown(box, simple && i == shown_->currentIndex());
        }
        form_.panel_.SetShown(row.area, simple && i == shown_->currentIndex());
    }
    const auto harness = lines ? generators::DescribeHarness(lines.value, document::HarnessOf(form_.Read()))
                               : kernel::Result<generators::Harness>{};
    if (harness && *plan_) {
        note_->setText(form_.Tr("%1 wires and %2 connectors. The bundle is up to %3 thick.")
                           .arg((*plan_)->wires.size())
                           .arg((*plan_)->connectors.size())
                           .arg(viewport::LengthText(harness.value.thickest, form_.panel_.Unit(), 1)));
        return;
    }
    const auto wire = static_cast<std::size_t>(std::max(0, shown_->currentIndex()));
    if (!harness || wire >= harness.value.wireLengths.size()) {
        note_->clear(); // The preview says why.
        return;
    }
    note_->setText(form_.Tr("Wire %1 is %2 long. The bundle is up to %3 thick.")
                       .arg(wire + 1)
                       .arg(viewport::LengthText(harness.value.wireLengths[wire], form_.panel_.Unit(), 1),
                            viewport::LengthText(harness.value.thickest, form_.panel_.Unit(), 1)));
}

void FeatureForm::Harness() {
    (new HarnessForm(*this))->Run();
}

} // namespace spark3d::ui::desktop
