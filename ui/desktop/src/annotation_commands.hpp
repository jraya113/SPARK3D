#pragma once

#include "spark3d/mbd/annotations.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QString>

#include <memory>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

class DesktopWorkspace;
struct AnnotationModel;

/// Annotations on the model: sizes, tolerances, datums, signs and notes.
class AnnotationCommands final : public QObject {
    Q_OBJECT

public:
    explicit AnnotationCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    struct AnnotationRow {
        int id = 0;
        QString kind; // Such as "Datum"
        QString text;
        QString icon;
        bool hidden = false;
        bool otherView = false; // The view that is shown leaves it out
        bool lost = false; // A face or edge that it is about is gone
    };
    /// The one that is selected, or 0
    [[nodiscard]] int Selected() const { return selectedAnnotation_; }
    /// False when none was
    bool Unselect() { return std::exchange(selectedAnnotation_, 0) != 0; }
    void ExchangeSelected(int& with) { std::swap(selectedAnnotation_, with); }
    /// What Annotations() has worked out, to put it back after work on another document
    [[nodiscard]] std::shared_ptr<AnnotationModel> Kept() const { return annotations_; }
    void Keep(std::shared_ptr<AnnotationModel> model) { annotations_ = std::move(model); }

    /// Up to date with the document. Valid until the document changes.
    [[nodiscard]] AnnotationModel& Annotations();
    [[nodiscard]] std::vector<drawing::ModelAnnotation> ShownAnnotations();
    [[nodiscard]] std::vector<AnnotationRow> AnnotationRows();
    void RefreshAnnotations();
    /// Selects it together with the faces or edges that it is about.
    void SelectAnnotation(int id);
    void DragAnnotation(int id, const kernel::Vec3& by, bool done);
    /// Edits it after a double-click.
    void OnAnnotationActivated(int id);
    void DeleteAnnotation(int id);
    void HideAnnotation(int id, bool hide);
    void BuildAnnotateTab();

private:
    friend class StackUpPanel; // The panel for the tolerances that add up
    friend class RulesPanel; // The panel of Annotate by Rules
    friend class AnnotationReports;
    friend class AnnotationEditing; // The panel of an annotation in the 3D view
    bool StoreAnnotations(const mbd::AnnotationSet& set, const QString& success);
    void ShowOnModel(std::vector<drawing::ModelAnnotation> annotations, int selected);
    [[nodiscard]] viewport::SelectionInfo ItemOf(const mbd::Reference& reference) const;
    /// False, with a message, when nothing can be annotated.
    bool MayAnnotate();
    void EditAnnotation(int id);
    /// One without an ID is new.
    void EditAnnotation(mbd::Annotation item);
    void OnAnnotationSettings();
    void OnCheckAnnotations();
    void OnSuggestTolerances();
    void OnAnnotateByRules();
    void OnShowAnnotations();
    void OnStackUp();

    DesktopWorkspace& workspace_;
    std::shared_ptr<AnnotationModel> annotations_;
    int selectedAnnotation_ = 0;
};

/// How the user looks at the model, for annotations
mbd::Sight SightOf(const viewport::CameraState& camera);

} // namespace spark3d::ui::desktop
