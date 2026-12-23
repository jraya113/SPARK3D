// How the 3D view looks: visual styles, the ground, shadows, what is shown, and section views.
#include "ribbon_builder.hpp"
#include "section_tool.hpp"
#include "settings.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QActionGroup>
#include <QMenu>
#include <QToolButton>

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using viewport::DisplayMode;
using viewport::GroundAndShadows;
using viewport::ObjectVisibility;

namespace {

struct Style {
    DisplayMode mode;
    const char* button; // Also what the setting is called
    const char* icon;
    const char* label;
};
// In the order of Autodesk Inventor
constexpr Style kStyles[] = {
    {DisplayMode::Realistic, "realisticButton", "style-realistic", QT_TRANSLATE_NOOP("DesktopWorkspace", "Realistic")},
    {DisplayMode::Shaded, "shadedButton", "shaded", QT_TRANSLATE_NOOP("DesktopWorkspace", "Shaded")},
    {DisplayMode::ShadedWithEdges, "shadedEdgesButton", "shaded-edges", QT_TRANSLATE_NOOP("DesktopWorkspace", "Shaded with Edges")},
    {DisplayMode::ShadedWithHiddenEdges, "shadedHiddenEdgesButton", "style-shaded-hidden",
     QT_TRANSLATE_NOOP("DesktopWorkspace", "Shaded with Hidden Edges")},
    {DisplayMode::Wireframe, "wireframeButton", "wireframe", QT_TRANSLATE_NOOP("DesktopWorkspace", "Wireframe")},
    {DisplayMode::WireframeWithHiddenEdges, "wireframeHiddenEdgesButton", "style-wireframe-hidden",
     QT_TRANSLATE_NOOP("DesktopWorkspace", "Wireframe with Hidden Edges")},
    {DisplayMode::WireframeVisibleEdges, "wireframeVisibleEdgesButton", "style-wireframe-visible",
     QT_TRANSLATE_NOOP("DesktopWorkspace", "Wireframe with Visible Edges Only")},
    {DisplayMode::Monochrome, "monochromeButton", "style-monochrome", QT_TRANSLATE_NOOP("DesktopWorkspace", "Monochrome")},
    {DisplayMode::Watercolor, "watercolorButton", "style-watercolor", QT_TRANSLATE_NOOP("DesktopWorkspace", "Watercolor")},
    {DisplayMode::SketchIllustration, "sketchIllustrationButton", "style-sketch",
     QT_TRANSLATE_NOOP("DesktopWorkspace", "Sketch Illustration")},
    {DisplayMode::TechnicalIllustration, "technicalIllustrationButton", "style-technical",
     QT_TRANSLATE_NOOP("DesktopWorkspace", "Technical Illustration")},
};

struct Shadow {
    bool GroundAndShadows::* value;
    const char* action;
    const char* label;
};
constexpr Shadow kShadows[] = {
    {&GroundAndShadows::groundShadow, "groundShadowsButton", QT_TRANSLATE_NOOP("DesktopWorkspace", "Ground Shadows")},
    {&GroundAndShadows::objectShadows, "objectShadowsButton", QT_TRANSLATE_NOOP("DesktopWorkspace", "Object Shadows")},
    {&GroundAndShadows::ambientShadows, "ambientShadowsButton", QT_TRANSLATE_NOOP("DesktopWorkspace", "Ambient Shadows")},
};

struct Visible {
    bool ObjectVisibility::* value;
    const char* action;
    const char* label;
};
constexpr Visible kVisible[] = {
    {&ObjectVisibility::originPlanes, "showOriginPlanes", QT_TRANSLATE_NOOP("DesktopWorkspace", "Origin Planes")},
    {&ObjectVisibility::originAxes, "showOriginAxes", QT_TRANSLATE_NOOP("DesktopWorkspace", "Origin Axes")},
    {&ObjectVisibility::originPoint, "showOriginPoint", QT_TRANSLATE_NOOP("DesktopWorkspace", "Center Point")},
    {&ObjectVisibility::workPlanes, "showWorkPlanes", QT_TRANSLATE_NOOP("DesktopWorkspace", "Work Planes")},
    {&ObjectVisibility::sketches, "showSketches", QT_TRANSLATE_NOOP("DesktopWorkspace", "Sketches")},
    {&ObjectVisibility::surfaces, "showSurfaces", QT_TRANSLATE_NOOP("DesktopWorkspace", "Surfaces")},
    {&ObjectVisibility::annotations, "showAnnotations", QT_TRANSLATE_NOOP("DesktopWorkspace", "3D Annotations")},
    {&ObjectVisibility::welds, "showWelds", QT_TRANSLATE_NOOP("DesktopWorkspace", "Welds")},
};

QString StyleSetting() {
    return QStringLiteral("view/style");
}

QString Named(const char* action) {
    return QStringLiteral("view/") + QString::fromLatin1(action);
}

constexpr const char* kGround = "groundPlaneButton";
constexpr const char* kReflections = "reflectionsButton";

GroundAndShadows StoredGround() {
    const auto settings = Settings();
    GroundAndShadows stored;
    stored.ground = settings.value(Named(kGround), false).toBool();
    stored.reflections = settings.value(Named(kReflections), false).toBool();
    for (const auto& shadow : kShadows) {
        stored.*shadow.value = settings.value(Named(shadow.action), false).toBool();
    }
    return stored;
}

DisplayMode StoredStyle() {
    const QString name = Settings().value(StyleSetting()).toString();
    for (const auto& style : kStyles) {
        if (name == QLatin1String(style.button)) {
            return style.mode;
        }
    }
    return DisplayMode::ShadedWithEdges;
}

} // namespace

QWidget* DesktopWorkspace::MakeStyleButton() {
    visualStyle_ = StoredStyle();
    auto* button = MakeLargeButton(this, {QStringLiteral("visualStyleButton"), tr("Visual\nStyle"), QStringLiteral("shaded-edges"),
                                          {}, tr("How the bodies and their edges are drawn")});
    button->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(button);
    auto* group = new QActionGroup(menu);
    for (const auto& style : kStyles) {
        auto* action = menu->addAction(tr(style.label), this, [this, mode = style.mode]() { SetVisualStyle(mode); });
        action->setObjectName(QString::fromLatin1(style.button));
        action->setCheckable(true);
        SetThemedIcon(action, QString::fromLatin1(style.icon));
        group->addAction(action);
    }
    button->setMenu(menu);
    return button;
}

QWidget* DesktopWorkspace::MakeShadowButtons() {
    groundAndShadows_ = StoredGround();
    const auto change = [this](bool GroundAndShadows::* value) {
        return [this, value]() {
            auto wanted = groundAndShadows_;
            wanted.*value = !(wanted.*value);
            SetGroundAndShadows(wanted);
        };
    };
    auto* column = MakeSmallButtons(
        this, {{QStringLiteral("shadowsButton"), tr("Shadows"), QStringLiteral("shadows"), {}, tr("Shadows on the ground and on the model")},
               {QString::fromLatin1(kGround), tr("Ground Plane"), QStringLiteral("ground-plane"), {},
                tr("Shows a floor with a grid below the model")},
               {QString::fromLatin1(kReflections), tr("Reflections"), QStringLiteral("reflections"), {},
                tr("Mirrors the model in the ground")}});
    // Not commands of the ribbon, because those close the panel that is open.
    for (const auto& [name, value] : {std::pair{kGround, &GroundAndShadows::ground}, std::pair{kReflections, &GroundAndShadows::reflections}}) {
        auto* button = column->findChild<QToolButton*>(QString::fromLatin1(name));
        button->setCheckable(true);
        connect(button, &QToolButton::clicked, this, change(value));
    }
    auto* shadows = column->findChild<QToolButton*>(QStringLiteral("shadowsButton"));
    shadows->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(shadows);
    auto* all = menu->addAction(tr("All Shadows"), this, [this]() {
        auto wanted = groundAndShadows_;
        const bool on = !(wanted.groundShadow && wanted.objectShadows && wanted.ambientShadows);
        wanted.groundShadow = wanted.objectShadows = wanted.ambientShadows = on;
        SetGroundAndShadows(wanted);
    });
    all->setObjectName(QStringLiteral("allShadowsButton"));
    all->setCheckable(true);
    menu->addSeparator();
    for (const auto& shadow : kShadows) {
        auto* action = menu->addAction(tr(shadow.label), this, change(shadow.value));
        action->setObjectName(QString::fromLatin1(shadow.action));
        action->setCheckable(true);
    }
    shadows->setMenu(menu);
    return column;
}

QWidget* DesktopWorkspace::MakeVisibilityButton() {
    auto* button = MakeLargeButton(this, {QStringLiteral("objectVisibilityButton"), tr("Object\nVisibility"), QStringLiteral("object-visibility"),
                                          {}, tr("Hides or shows all things of one kind in the 3D view")});
    button->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(button);
    const auto all = [this](bool on) {
        return [this, on]() {
            ObjectVisibility kinds;
            for (const auto& kind : kVisible) {
                kinds.*kind.value = on;
            }
            SetObjectVisibility(kinds);
        };
    };
    menu->addAction(tr("Show All"), this, all(true))->setObjectName(QStringLiteral("showAllKinds"));
    menu->addAction(tr("Hide All"), this, all(false))->setObjectName(QStringLiteral("hideAllKinds"));
    menu->addSeparator();
    for (const auto& kind : kVisible) {
        auto* action = menu->addAction(tr(kind.label), this, [this, value = kind.value]() {
            auto kinds = objectVisibility_;
            kinds.*value = !(kinds.*value);
            SetObjectVisibility(kinds);
        });
        action->setObjectName(QString::fromLatin1(kind.action));
        action->setCheckable(true);
    }
    button->setMenu(menu);
    return button;
}

void DesktopWorkspace::SetVisualStyle(DisplayMode mode) {
    visualStyle_ = mode;
    for (const auto& style : kStyles) {
        if (style.mode == mode) {
            Settings().setValue(StyleSetting(), QString::fromLatin1(style.button));
            emit StatusMessage(tr("Visual style: %1").arg(tr(style.label)));
        }
    }
    ShowViewLook();
}

QStringList DesktopWorkspace::StyleNames() {
    QStringList names;
    for (const auto& style : kStyles) {
        names << tr(style.label);
    }
    return names;
}

int DesktopWorkspace::CurrentStyle() const {
    const auto it = std::find_if(std::begin(kStyles), std::end(kStyles), [this](const auto& style) { return style.mode == visualStyle_; });
    return static_cast<int>(it - std::begin(kStyles));
}

void DesktopWorkspace::ChooseStyle(int style) {
    if (style >= 0 && style < static_cast<int>(std::size(kStyles))) {
        SetVisualStyle(kStyles[style].mode);
    }
}

void DesktopWorkspace::SetGroundAndShadows(const GroundAndShadows& wanted) {
    groundAndShadows_ = wanted;
    auto settings = Settings();
    settings.setValue(Named(kGround), wanted.ground);
    settings.setValue(Named(kReflections), wanted.reflections);
    for (const auto& shadow : kShadows) {
        settings.setValue(Named(shadow.action), wanted.*shadow.value);
    }
    ShowViewLook();
}

void DesktopWorkspace::SetObjectVisibility(const ObjectVisibility& kinds) {
    objectVisibility_ = kinds;
    ShowViewLook();
}

void DesktopWorkspace::ShowViewLook() {
    const auto check = [this](const char* name, bool on) {
        if (auto* action = findChild<QAction*>(QString::fromLatin1(name))) {
            action->setChecked(on);
        } else if (auto* button = findChild<QToolButton*>(QString::fromLatin1(name))) {
            button->setChecked(on);
        }
    };
    for (const auto& style : kStyles) {
        check(style.button, style.mode == visualStyle_);
        if (auto* action = findChild<QAction*>(QString::fromLatin1(style.button))) { // Its icon hides the check mark.
            auto font = action->font();
            font.setBold(style.mode == visualStyle_);
            action->setFont(font);
        }
        if (auto* button = findChild<QToolButton*>(QStringLiteral("visualStyleButton")); button && style.mode == visualStyle_) {
            SetThemedIcon(button, QString::fromLatin1(style.icon), 32);
        }
    }
    check(kGround, groundAndShadows_.ground);
    check(kReflections, groundAndShadows_.reflections);
    for (const auto& shadow : kShadows) {
        check(shadow.action, groundAndShadows_.*shadow.value);
    }
    check("allShadowsButton", groundAndShadows_.groundShadow && groundAndShadows_.objectShadows && groundAndShadows_.ambientShadows);
    for (const auto& kind : kVisible) {
        check(kind.action, objectVisibility_.*kind.value);
    }
    if (!viewport_) {
        return;
    }
    if (viewport_->CurrentDisplayMode() != visualStyle_) {
        viewport_->SetDisplayMode(visualStyle_);
    }
    if (!(viewport_->CurrentGroundAndShadows() == groundAndShadows_)) {
        viewport_->SetGroundAndShadows(groundAndShadows_);
    }
    if (!(viewport_->CurrentObjectVisibility() == objectVisibility_)) {
        viewport_->SetObjectVisibility(objectVisibility_);
    }
}

// --- Section views ---

void DesktopWorkspace::BuildSectionTool() {
    BuildPartTools();
    sectionTool_ = new SectionTool(session_, viewportHost_);
    connect(sectionTool_, &SectionTool::Message, this, &DesktopWorkspace::StatusMessage);
    connect(sectionTool_, &SectionTool::PlaneWanted, this, [this](const QString& request) {
        if (request.isEmpty()) {
            ChoosePlane(false);
        } else {
            AskForPlane(request);
        }
    });
}

void DesktopWorkspace::StartSection(viewport::SectionView::Kind kind) {
    if (!viewport_ || !RequireBodies()) {
        return;
    }
    std::optional<kernel::Plane3> chosen;
    if (const auto datum = SelectedPlane()) {
        chosen = datum->place;
    } else if (selection_.kind == viewport::SelectionKind::Face) {
        if (const auto face = session_.GetFacePlane(selection_.bodyId, selection_.subId)) {
            chosen = face.value;
        }
    }
    viewport_->ClearSelection();
    sectionTool_->Start(kind, chosen);
}

void DesktopWorkspace::CutAtChosenPlane() {
    std::optional<kernel::Plane3> plane;
    if (const auto datum = SelectedPlane()) {
        plane = datum->place;
    } else if (selection_.kind == viewport::SelectionKind::Face) {
        const auto face = session_.GetFacePlane(selection_.bodyId, selection_.subId);
        if (!face) {
            Refuse(tr("This face is not flat. Click a flat face or a plane."));
            viewport_->ClearSelection();
            return;
        }
        plane = face.value;
    }
    if (plane) {
        ClearError();
        viewport_->ClearSelection();
        sectionTool_->TakePlane(*plane);
    }
}

} // namespace spark3d::ui::desktop
