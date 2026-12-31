// The panels of the Building tab for whole buildings, and levels, and what all panels have in common. Those for new
// parts are in building_part_forms.cpp, and those for parts that are there already in building_change_forms.cpp.
#include "building_forms.hpp"

#include "building_clicks.hpp"
#include "building_fields.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/roofs.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QSpinBox>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using Made = bim::Result<std::string>;

TopFields::TopFields(ParameterDialog& panel, const IfcDocument& building, const bim::IfcElement& old) : levels_(building.Levels()) {
    QStringList names{BuildingForms::Tr("A height of its own")};
    const std::string tied = bim::TopLevelOf(old);
    int at = 0;
    double gap = 0.25;
    for (const auto& level : levels_) {
        names << QString::fromStdString(level.name);
        if (level.globalId == tied) {
            at = static_cast<int>(names.size()) - 1;
            gap = level.elevationMeters - old.bounds.max.z;
        }
    }
    const std::string under = bim::RoofOver(old);
    for (const auto& part : building.Elements()) {
        if (part.type == bim::IfcElementType::Roof && part.form && !part.form->slopes.empty()) {
            roofs_.push_back(part.globalId);
            names << QString::fromStdString(part.name);
            at = part.globalId == under ? static_cast<int>(names.size()) - 1 : at;
        }
    }
    upTo_ = panel.AddChoice(QStringLiteral("upTo"), BuildingForms::Tr("Up to:"), names);
    upTo_->setCurrentIndex(at);
    gap_ = panel.AddLength(QStringLiteral("gap"), BuildingForms::Tr("Below that level:"), gap * kMm, -kFar, kFar);
    auto* height = panel.findChild<ValueBox*>(QStringLiteral("height"));
    const auto show = [&panel, height, upTo = upTo_, gapBox = gap_, levels = static_cast<int>(levels_.size())]() {
        panel.SetShown(height, upTo->currentIndex() == 0);
        panel.SetShown(gapBox, upTo->currentIndex() > 0 && upTo->currentIndex() <= levels);
    };
    QObject::connect(upTo_, &QComboBox::currentIndexChanged, &panel, show);
    show();
}

Made TopFields::Apply(IfcDocument& made, const std::string& id) const {
    const int chosen = upTo_->currentIndex();
    const bool isUnderRoof = chosen > static_cast<int>(levels_.size());
    auto part = *made.FindElement(id);
    if (chosen <= 0 || isUnderRoof) {
        bim::TieTop(part, {});
        made.UpdateElement(part);
    }
    if (isUnderRoof) {
        const auto done = bim::AttachWalls(made, roofs_[static_cast<std::size_t>(chosen - 1) - levels_.size()], {id});
        return done ? Made::Success(id) : Made::Failure(done.error);
    }
    if (!bim::RoofOver(part).empty()) {
        bim::DetachWalls(made, {id});
        part = *made.FindElement(id);
    }
    if (chosen <= 0) {
        return Made::Success(id);
    }
    const auto& level = levels_[static_cast<std::size_t>(chosen - 1)];
    auto form = bim::FormOf(part);
    const double height = form && form->line.size() == 2 ? level.elevationMeters - Meters(gap_) - form->line.front().z : 0.0;
    if (height < 0.05) {
        return Made::Failure(BuildingForms::Tr("%1 is not above the bottom of the wall.").arg(QString::fromStdString(level.name)).toStdString());
    }
    form->height = height;
    if (const auto changed = bim::ChangeForm(made, id, std::move(*form)); !changed) {
        return Made::Failure(changed.error);
    }
    part = *made.FindElement(id);
    bim::TieTop(part, level.globalId);
    made.UpdateElement(part);
    return Made::Success(id);
}

QString BuildingForms::VolumeText(double cubicMeters) {
    const double size = std::abs(cubicMeters);
    return QString::number(cubicMeters, 'f', size > 0.0 && size < 0.01 ? 5 : 3);
}

QString BuildingForms::Tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::desktop::Building", text);
}

QString BuildingForms::TradeName(bim::IfcDiscipline trade) {
    switch (trade) {
    case bim::IfcDiscipline::Architecture: return Tr("Architecture");
    case bim::IfcDiscipline::Structure: return Tr("Structure");
    case bim::IfcDiscipline::MEP: return Tr("Ducts and pipes");
    case bim::IfcDiscipline::Site: return Tr("Site");
    }
    return {};
}

void BuildingForms::Prepare(ParameterDialog& panel) const {
    panel.SetEvaluator(host_.evaluate);
}

bool BuildingForms::Run(ParameterDialog& panel, IfcDocument& building, std::string& id, const Make& make, BuildingClicks* clicks,
                        const std::function<std::string()>& level) const {
    IfcDocument trial;
    std::string made;
    const auto attempt = [&]() {
        trial = building;
        const auto out = make(trial);
        made = out.value;
        return out ? QString() : QString::fromStdString(out.error);
    };
    panel.SetCheck(attempt);
    bool isQuick = true;
    bool isShown = false;
    const auto preview = [&]() {
        QElapsedTimer time;
        time.start();
        const bool isMade = isQuick && host_.show && attempt().isEmpty();
        if (isMade) {
            bim::UpdateShapes(trial);
            host_.show(&trial);
        } else if (isShown) {
            host_.show(nullptr);
        }
        isShown = isMade;
        if (clicks && clicks->HasView()) {
            clicks->SetBuilding(isMade ? trial : building, level ? level() : std::string());
        }
        isQuick = time.elapsed() < 400; // In a very large building only the result is drawn.
    };
    QTimer soon; // Several changes at once make one picture.
    soon.setSingleShot(true);
    QObject::connect(&soon, &QTimer::timeout, &panel, preview);
    const auto start = [&soon]() { soon.start(0); };
    if (host_.show) {
        QObject::connect(&panel, &ParameterDialog::ValueChanged, &soon, start);
    }
    if (clicks && clicks->HasView()) {
        QObject::connect(clicks, &BuildingClicks::Changed, &soon, start);
        QObject::connect(clicks, &BuildingClicks::Told, &panel, &ParameterDialog::SetHint);
        clicks->UseByTouch(host_.byTouch);
        clicks->SetBuilding(building, level ? level() : std::string());
    }
    const bool isAccepted = panel.Run();
    soon.stop();
    if (clicks) {
        clicks->SetOn(false);
    }
    if (!isAccepted) {
        if (isShown) {
            host_.show(nullptr);
        }
        return false;
    }
    building = std::move(trial);
    id = made;
    return true;
}

bool BuildingForms::AskNew(IfcDocument& building, bool replaces) {
    ParameterDialog panel(Tr("New Building"), host_.window);
    Prepare(panel);
    auto* start = panel.AddChoice(QStringLiteral("start"), Tr("Start with:"), {Tr("Empty levels"), Tr("Example: office"), Tr("Example: house with a gable roof"), Tr("Example: tower")});
    auto* name = panel.AddText(QStringLiteral("buildingName"), Tr("Name:"), Tr("Building"));
    auto* levels = panel.AddCount(QStringLiteral("levels"), Tr("Levels:"), 2, 1, 60);
    auto* height = panel.AddLength(QStringLiteral("storyHeight"), Tr("Height of a story:"), 3000.0, 1000.0, 20000.0);
    const auto show = [&]() {
        panel.SetShown(levels, start->currentIndex() == 0 || start->currentIndex() == 3);
        panel.SetShown(height, start->currentIndex() == 0);
    };
    QObject::connect(start, &QComboBox::currentIndexChanged, &panel, show);
    show();
    if (replaces) {
        panel.SetHint(Tr("This takes the place of the building in this document. Undo brings it back."));
    }
    std::string none;
    return Run(panel, building, none, [&](IfcDocument& made) {
        switch (start->currentIndex()) {
        case 1: made = bim::BimViewerSession::BuildDemoOfficeBuilding(); break;
        case 2: made = bim::BimViewerSession::BuildGableHouseTemplate(); break;
        case 3: made = bim::BimViewerSession::BuildTowerTemplate(levels->value()); break;
        default: made = bim::EmptyBuilding({}, levels->value(), Meters(height)); break;
        }
        made.SetProjectName(TextOf(name));
        return Made::Success({});
    });
}

bool BuildingForms::AskLevel(IfcDocument& building, std::string& levelId) {
    const auto old = building.FindLevel(levelId);
    ParameterDialog panel(old ? Tr("Edit Level") : Tr("Level"), host_.window);
    Prepare(panel);
    double top = 0.0;
    double story = 3.0;
    for (const auto& level : building.Levels()) {
        story = level.elevationMeters > top ? level.elevationMeters - top : story;
        top = std::max(top, level.elevationMeters);
    }
    const QString next = Tr("Level %1").arg(building.Levels().size() + 1);
    auto* name = panel.AddText(QStringLiteral("levelName"), Tr("Name:"), old ? QString::fromStdString(old->name) : next);
    auto* height = panel.AddLength(QStringLiteral("elevation"), Tr("Height above zero:"),
                                   (old ? old->elevationMeters : building.Levels().empty() ? 0.0 : top + story) * kMm, -kFar, kFar);
    return Run(panel, building, levelId, [&](IfcDocument& made) {
        if (TextOf(name).empty()) {
            return Made::Failure(Tr("The level needs a name.").toStdString());
        }
        if (!old) {
            const auto id = bim::NewLevelId(made);
            made.AddLevel({id, TextOf(name), Meters(height)});
            return Made::Success(id);
        }
        bim::BimConstraints::AdjustLevelElevation(made, old->globalId, Meters(height));
        made.UpdateLevel({old->globalId, TextOf(name), Meters(height)});
        return Made::Success(old->globalId);
    });
}

} // namespace spark3d::ui::desktop
