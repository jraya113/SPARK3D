#pragma once

#include "render_building_inputs.hpp"
#include "render_parts.hpp"
#include "render_settings.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/ui/shell/workspace_host.hpp"

#include <QWidget>

#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <set>
#include <thread>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace spark3d::ui::desktop {

class RenderCanvas;
class ValueBox;

/// The Render tab: a photorealistic picture of the model that keeps improving, and beside it the
/// panels with the materials, the light, the background, the camera and the finished picture.
class RenderPage final : public QWidget {
    Q_OBJECT

public:
    using Panel = shell::RenderPanel;

    RenderPage(const document::ICommandSession& session, QWidget* parent);
    ~RenderPage() override;

    /// Starts and stops the work on the picture. It only runs while the page is shown.
    void SetActive(bool active);
    /// Tells how the browser calls a body. Without it, the list has the names from the document.
    void NameBodies(std::function<QString(const std::string&)> nameOf) { nameOf_ = std::move(nameOf); }
    /// Takes over the bodies of the document, and the finish that they have in the 3D view.
    void SyncDocument(const std::string& appearanceId);
    /// The building beside the bodies, or null. SyncDocument takes it over.
    void ShowBuilding(std::shared_ptr<const RenderBuilding> building) { building_ = std::move(building); }
    [[nodiscard]] bool HasBuilding() const noexcept { return building_ != nullptr; }
    /// Starts from this view.
    void TakeCamera(const viewport::CameraState& camera);
    void ShowPanel(Panel panel);

    [[nodiscard]] const RenderSettings& Settings() const noexcept { return settings_; }
    /// Replaces everything, as when a document is opened. Cannot be undone.
    void Reset(const RenderSettings& settings);
    /// Changes the settings so that Undo can bring back the old ones. Changes with the same `kind`
    /// that follow each other quickly count as one.
    void Change(const RenderSettings& settings, const QString& kind);
    bool Undo();
    bool Redo();

    [[nodiscard]] RenderCanvas& Canvas() { return *canvas_; }
    void FitAll();
    /// Looks at the model from a corner.
    void ShowCorner();
    void OpenPhoto();
    /// Uses a file with surroundings as the light. False when it cannot be read.
    bool UsePhoto(const QString& file);
    /// Adds a folder with pictures of a surface to the materials and applies it. False when that fails.
    bool UseMaterialFolder(const QString& folder);

    /// Makes the finished picture and saves it. The page shows the progress and can cancel.
    void SavePicture(const QString& file);
    [[nodiscard]] bool IsSaving() const noexcept { return saver_ != nullptr; }
    void CancelSaving();

    /// What gets the next material: a body, one of its faces, or everything when both are empty.
    void Select(const std::string& bodyId, const std::string& faceId);
    /// The next material is for all of these. Everything when there are none.
    void Select(std::set<RenderTarget> targets);
    [[nodiscard]] const std::set<RenderTarget>& Selected() const noexcept { return selected_; }
    /// Adds all copies of the selected parts.
    void SelectCopies();
    void ApplyMaterial(const std::string& materialId);

    /// Puts a lamp beside the camera, aimed at the middle of the model. `spot` gives it a beam.
    void AddLamp(bool spot);
    void DeleteLamp();
    /// The lamp that the panel shows. Negative for none.
    [[nodiscard]] int SelectedLamp() const noexcept { return lamp_; }
    void SelectLamp(int lamp);

    // --- For the tablet, which shows the picture and the panels in its own way ---
    void UseByTouch(bool on);
    [[nodiscard]] shell::HostRenderState State() const;
    /// The inputs of a panel. Whatever is added to a panel is on the tablet, too.
    [[nodiscard]] std::vector<shell::HostControl> Controls(Panel panel) const;
    void SetControl(const QString& name, double value);
    [[nodiscard]] std::vector<shell::HostMaterial> ListedMaterials() const;
    void Search(const QString& text);
    [[nodiscard]] static QImage MaterialPicture(const QString& id);

    /// How many passes the shown picture has.
    [[nodiscard]] int PassesShown() const noexcept { return passesShown_; }

signals:
    void Message(const QString& text);
    void Refused(const QString& reason);
    void SettingsChanged();
    void Saved(const QString& file);
    void Changed(shell::RenderChange what);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    /// The lamps that the user places
    void AddLamps(QWidget* page, QFormLayout* form);
    void AddPlace(std::array<QDoubleSpinBox*, 3>& boxes, const std::array<const char*, 3>& names, const QString& title,
                  const QString& spoken, kernel::Vec3 RenderLamp::*member, const std::array<QString, 3>& axes, QFormLayout* form,
                  QWidget* page);
    QWidget* ConnectLighting(QWidget* page);
    struct Body {
        std::string id;
        QString name;
        kernel::Shape shape;
        kernel::BoundingBox bounds;
        std::shared_ptr<const render::Mesh> mesh;
        std::vector<std::string> faces; // IDs, by the index in the shape
        std::vector<RenderPart> parts;  // Of a placed assembly
        std::string kind;               // As in RenderPart
        std::shared_ptr<const RenderBuilding> building; // Its faces have looks of their own
    };
    struct Print {
        std::shared_ptr<const document::PictureFile> file; // `picture` was made from it
        render::Decal decal;
        std::string bodyId;
    };
    struct Finished {
        QImage image;
        int passes = 0;
    };

    [[nodiscard]] QWidget* BuildMaterials();
    [[nodiscard]] QWidget* BuildLighting();
    [[nodiscard]] QWidget* BuildBackground();
    [[nodiscard]] QWidget* BuildCamera();
    [[nodiscard]] QWidget* BuildPicture();
    void FillMaterialList();
    /// Shows the lengths of the panels in the unit of the document.
    void ShowUnit();
    void ShowSettings();
    void ShowLampMarks();
    /// Changes the selected lamp.
    template <typename Edit>
    void SetLamp(const QString& kind, const Edit& edit);
    [[nodiscard]] bool IsColor(const QWidget* input) const;
    [[nodiscard]] QWidget* PageOf(Panel panel) const;
    void ShowProgress(const QString& text);
    /// Changes one setting from an input.
    template <typename Edit>
    void Set(const QString& kind, const Edit& edit);

    [[nodiscard]] render::Material MaterialOf(const std::string& id);
    [[nodiscard]] std::shared_ptr<const render::PreparedScene> Prepare();
    /// Takes over the pictures on the bodies. True when they are not the same as before.
    bool SyncDecals();
    [[nodiscard]] kernel::BoundingBox Bounds() const;
    [[nodiscard]] render::Camera CurrentCamera() const;
    /// The scene or the camera is another one now.
    void Restart(bool sceneChanged, bool quick);
    void WaitForSnapshot();
    void Poll();
    void FinishSaving();
    void OnClicked(double x, double y, bool add);
    void MarkSelection();
    [[nodiscard]] QString NameOfSelection() const;
    /// Empty: as in the model. kMixed when the selected parts have different ones.
    [[nodiscard]] std::string MaterialOfSelection() const;
    [[nodiscard]] const Body* FindBody(const std::string& id) const;
    /// The innermost part with this face, or the whole body.
    [[nodiscard]] static RenderTarget PartWithFace(const Body& body, int face);
    /// The material that `target` has, by itself or from what is around it. Empty: as in the model.
    [[nodiscard]] std::string MaterialIdOf(const RenderSettings& settings, const RenderTarget& target) const;
    [[nodiscard]] QString NameOfMaterial(const std::string& id) const;
    /// The bodies and parts with the same kind as a selected one.
    [[nodiscard]] std::set<RenderTarget> CopiesOfSelection() const;
    void FillPartList();
    void ShowPartList();
    void OnPartListClicked();
    void Toggle(const RenderTarget& target);
    void StartThumbnails();
    void ShowThumbnail(const QString& id, const QImage& image);

    const document::ICommandSession& session_;
    std::function<QString(const std::string&)> nameOf_;
    std::vector<Body> bodies_;
    std::shared_ptr<const RenderBuilding> building_;
    std::vector<Print> prints_; // The pictures on the bodies
    std::string appearance_;
    bool framed_ = false; // The camera was aimed at bodies
    bool active_ = false;
    bool paused_ = false; // Goes on when the page is shown again
    bool byTouch_ = false;

    RenderSettings settings_;
    std::vector<RenderSettings> undo_;
    std::vector<RenderSettings> redo_;
    QString lastKind_;
    std::chrono::steady_clock::time_point lastChange_;
    std::map<std::string, render::Material> folders_; // Loaded ones
    std::set<std::string> missing_;                   // Reported once
    QString photoFile_;
    std::shared_ptr<const render::Image> photo_;

    std::set<RenderTarget> selected_; // Empty for everything
    int lamp_ = -1;

    render::Renderer renderer_;
    std::shared_ptr<const render::PreparedScene> prepared_;
    std::future<Finished> snapshot_; // Runs on another thread, because it takes a moment
    int nextSnapshot_ = 1;
    int passesShown_ = 0;
    bool quick_ = false;
    bool waiting_ = false; // The camera has moved on since the quick picture was started
    bool waitingForScene_ = false;
    QTimer* poll_ = nullptr;
    QTimer* settle_ = nullptr; // Ends the quick picture once the camera rests

    std::unique_ptr<render::Renderer> saver_;
    QString saveFile_;
    std::future<QString> writing_; // The reason when the file could not be written

    std::thread thumbnails_;
    std::atomic<bool> stopThumbnails_{false};

    bool filling_ = false; // The inputs take over the settings, not the other way round
    RenderCanvas* canvas_ = nullptr;
    QVBoxLayout* canvasColumn_ = nullptr;
    QLabel* progressLabel_ = nullptr;
    QStackedWidget* panels_ = nullptr;
    QLabel* panelTitle_ = nullptr;

    QLabel* selectionLabel_ = nullptr;
    QTreeWidget* parts_ = nullptr;
    std::vector<QTreeWidgetItem*> partItems_; // From top to bottom
    QPushButton* copies_ = nullptr;
    QCheckBox* several_ = nullptr;
    QCheckBox* singleFaces_ = nullptr;
    QLineEdit* search_ = nullptr;
    QComboBox* group_ = nullptr;
    QListWidget* materials_ = nullptr;
    ValueBox* pictureWidth_ = nullptr;

    QComboBox* lighting_ = nullptr;
    QLabel* photoLabel_ = nullptr;
    QSlider* turn_ = nullptr;
    QSlider* brightness_ = nullptr;
    QSlider* sunHeight_ = nullptr;
    QCheckBox* follow_ = nullptr;
    QComboBox* lamps_ = nullptr;
    QPushButton* deleteLamp_ = nullptr;
    QCheckBox* lampOn_ = nullptr;
    QSlider* lampBrightness_ = nullptr;
    QPushButton* lampColor_ = nullptr;
    ValueBox* lampSize_ = nullptr;
    QDoubleSpinBox* lampBeam_ = nullptr;
    std::array<QDoubleSpinBox*, 3> lampPlace_{};
    std::array<QDoubleSpinBox*, 3> lampTarget_{};

    QComboBox* ground_ = nullptr;
    QComboBox* groundMaterial_ = nullptr;
    QComboBox* backdrop_ = nullptr;
    QPushButton* topColor_ = nullptr;
    QPushButton* bottomColor_ = nullptr;

    RenderBuildingInputs* buildingInputs_ = nullptr;
    QCheckBox* automatic_ = nullptr;
    QDoubleSpinBox* viewAngle_ = nullptr;
    QCheckBox* parallel_ = nullptr;
    QComboBox* aperture_ = nullptr;
    QSlider* exposure_ = nullptr;
    QComboBox* tone_ = nullptr;
    ValueBox* edges_ = nullptr;

    QComboBox* size_ = nullptr;
    QSpinBox* width_ = nullptr;
    QSpinBox* height_ = nullptr;
    QComboBox* quality_ = nullptr;
    QCheckBox* smooth_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QProgressBar* saveProgress_ = nullptr;
};

} // namespace spark3d::ui::desktop
