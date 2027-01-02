#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "animation_player.hpp"
#include "file_dialogs.hpp"
#include "parameter_units.hpp"
#include "picked_file.hpp"
#include "theme.hpp"
#include "value_box.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProgressDialog>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#ifdef SPARK3D_HAS_ASSEMBLY
#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/viewport/exploded_view.hpp"
#endif

namespace spark3d::ui::desktop {

using document::AnimationAction;

namespace {

constexpr int kFramesPerSecond = 30;
constexpr int kPreviewWidth = 640;
constexpr int kPreviewHeight = 360;

enum Column { What, From, To, Start, End, Gentle, Axis, ColumnCount };

/// Something that an action can change.
struct Target {
    AnimationAction::Kind kind{};
    std::string id;
    QString text;
    double now = 0.0;  // Its value in the document
    double then = 0.0; // A first proposal for the end
    QString unit;
    bool isLength = false;
};

std::array<double, 3> Rgb(const QColor& color) {
    return {color.redF(), color.greenF(), color.blueF()};
}

} // namespace

/// The window where an animation is made
class AnimationWindow {
public:
    explicit AnimationWindow(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    using Kind = AnimationAction::Kind;

    void ShowUnit(ValueBox& box, const Target& target);
    /// What an action can change
    void FindTargets();
    void BuildPlayer();
    QPushButton* AddButton(QHBoxLayout* row, const char* name, const QString& text);
    void BuildTable();
    void BuildButtons();
    void Say(const QString& text, bool isProblem);
    QString Problem();
    void Stop();
    void Show();
    /// After every change in the table
    void Update();
    void Fill(int select);
    void ConnectInputs();
    void OnPlay();
    void OnTimerTimeout();
    void OnSave();

    DesktopWorkspace& workspace_;
    document::LengthUnit unit_{};
    std::vector<Target> targets_;
    document::Animation animation_;
    std::optional<AnimationPlayer> player_;
    std::optional<QDialog> dialog_;
    QVBoxLayout* layout_ = nullptr;
    QLabel* picture_ = nullptr;
    QPushButton* playButton_ = nullptr;
    QSlider* slider_ = nullptr;
    QLabel* time_ = nullptr;
    QCheckBox* loop_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* addAction_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QComboBox* size_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QDialogButtonBox* closeButtons_ = nullptr;
    QTimer timer_;
    QElapsedTimer clock_;
    double startedAt_ = 0.0;
};

void AnimationWindow::Run() {
    unit_ = workspace_.Unit();
    animation_ = workspace_.CurrentAnimation();
    FindTargets();
    if (animation_.actions.empty()) {
        animation_.actions.push_back({}); // One turn of the model
    }

    viewport::PictureOptions look;
    look.appearance = workspace_.activeAppearanceId_.toStdString();
    look.looks = workspace_.bodyLooks_;
    look.top = Rgb(CurrentTheme().canvasTop);
    look.bottom = Rgb(CurrentTheme().canvasBottom);
    if (workspace_.viewport_) {
        look.camera = workspace_.viewport_->CaptureCameraState();
        look.centerMark = workspace_.viewport_->CenterMark();
    }
    look.exploded = workspace_.ExplodedShifts();
    look.trails = workspace_.exploded_.trails;
    look.hiddenBodies.assign(workspace_.hiddenBodies_.begin(), workspace_.hiddenBodies_.end());
    player_.emplace(workspace_.session_, look, workspace_.exploded_.on ? 100.0 : 0.0);

    dialog_.emplace(&workspace_);
    dialog_->setWindowTitle(DesktopWorkspace::tr("Animation"));
    dialog_->setObjectName(QStringLiteral("animationDialog"));
    layout_ = new QVBoxLayout(&*dialog_);

    BuildPlayer();
    BuildTable();

    message_ = new QLabel(&*dialog_);
    message_->setObjectName(QStringLiteral("animationMessage"));
    message_->setWordWrap(true);
    layout_->addWidget(message_);

    BuildButtons();

    timer_.setInterval(1000 / kFramesPerSecond);

    ConnectInputs();
    QObject::connect(saveButton_, &QPushButton::clicked, &*dialog_, [this] { OnSave(); });
    QObject::connect(closeButtons_, &QDialogButtonBox::accepted, &*dialog_, &QDialog::accept);
    QObject::connect(closeButtons_, &QDialogButtonBox::rejected, &*dialog_, &QDialog::reject);

    Fill(0);
    const bool accepted = dialog_->exec() == QDialog::Accepted;
    timer_.stop();
    if (accepted && animation_ != workspace_.CurrentAnimation()) {
        workspace_.StoreAnimation(animation_);
    }
}

void AnimationWindow::ShowUnit(ValueBox& box, const Target& target) {
    target.isLength ? box.ShowAsLength(unit_) : box.ShowAsNumber(target.unit);
}

void AnimationWindow::FindTargets() {
    targets_ = std::vector<Target>{{Kind::TurnView, {}, DesktopWorkspace::tr("Turn the model"), 0.0, 360.0, DesktopWorkspace::tr("°")},
                                   {Kind::ZoomView, {}, DesktopWorkspace::tr("Zoom"), 1.0, 2.0, DesktopWorkspace::tr("×")}};
    if (viewport::HasPartsToExplode(workspace_.session_)) {
        targets_.push_back({Kind::ExplodeView, {}, DesktopWorkspace::tr("Exploded view"), 0.0, 100.0, DesktopWorkspace::tr(" %")});
    }
    for (const auto& body : workspace_.session_.ListBodies()) {
        const QString name = workspace_.NameOfPart(body.id);
        const double size = std::max({body.bounds.SizeX(), body.bounds.SizeY(), body.bounds.SizeZ()});
        targets_.push_back({Kind::MovePart, body.id, DesktopWorkspace::tr("Move %1").arg(name), 0.0, std::max(1.0, std::round(size)), {}, true});
        targets_.push_back({Kind::TurnPart, body.id, DesktopWorkspace::tr("Turn %1").arg(name), 0.0, 90.0, DesktopWorkspace::tr("°")});
        targets_.push_back({Kind::ShowPart, body.id, DesktopWorkspace::tr("Show or hide %1").arg(name), 100.0, 0.0, DesktopWorkspace::tr(" %")});
    }
    const ParameterUnits units(workspace_.session_);
    for (const auto& p : workspace_.session_.ListGlobalParameters()) {
        const auto kind = units.KindOf(p.name);
        targets_.push_back({Kind::Parameter, p.name, DesktopWorkspace::tr("Parameter %1").arg(QString::fromStdString(p.name)), p.value,
                            p.value == 0.0 ? 10.0 : p.value * 1.5, kind == document::ValueKind::Angle ? units.Symbol(kind) : QString(),
                            kind == document::ValueKind::Length});
    }
#ifdef SPARK3D_HAS_ASSEMBLY
    const auto joints = workspace_.session_.GetAssemblyState().joints;
    for (const auto& feature : workspace_.session_.ListFeatures()) {
        const auto position = joints.find(feature.id);
        const auto kind = feature.parameters.find(document::param::kKind);
        if (position == joints.end() || kind == feature.parameters.end()) {
            continue;
        }
        const auto joint = static_cast<assembly::ConstraintKind>(static_cast<int>(kind->second));
        const QString name = QString::fromStdString(feature.name);
        if (assembly::CanTurn(joint)) {
            const double now = position->second.turnDeg;
            targets_.push_back({Kind::TurnJoint, feature.id, DesktopWorkspace::tr("Turn %1").arg(name), now, now + 360.0, DesktopWorkspace::tr("°")});
        }
        if (assembly::CanSlide(joint)) {
            const double now = position->second.slide;
            targets_.push_back({Kind::SlideJoint, feature.id, DesktopWorkspace::tr("Slide %1").arg(name), now, now + 20.0, {}, true});
        }
    }
#endif

    for (const auto& action : animation_.actions) {
        if (std::none_of(targets_.begin(), targets_.end(), [&](const auto& t) { return t.kind == action.kind && t.id == action.target; })) {
            targets_.push_back({action.kind, action.target, DesktopWorkspace::tr("Missing"), action.from, action.to, {}});
        }
    }
}

void AnimationWindow::BuildPlayer() {
    picture_ = new QLabel(&*dialog_);
    picture_->setObjectName(QStringLiteral("animationPicture"));
    picture_->setFixedSize(kPreviewWidth, kPreviewHeight);
    picture_->setAlignment(Qt::AlignCenter);
    picture_->setWordWrap(true);
    layout_->addWidget(picture_, 0, Qt::AlignHCenter);

    auto* controls = new QHBoxLayout;
    playButton_ = AddButton(controls, "playAnimation", DesktopWorkspace::tr("Play"));
    slider_ = new QSlider(Qt::Horizontal, &*dialog_);
    slider_->setObjectName(QStringLiteral("animationTime"));
    controls->addWidget(slider_, 1);
    time_ = new QLabel(&*dialog_);
    controls->addWidget(time_);
    loop_ = new QCheckBox(DesktopWorkspace::tr("Repeat"), &*dialog_);
    loop_->setObjectName(QStringLiteral("repeatAnimation"));
    controls->addWidget(loop_);
    layout_->addLayout(controls);
}

QPushButton* AnimationWindow::AddButton(QHBoxLayout* row, const char* name, const QString& text) {
    auto* button = new QPushButton(text, &*dialog_);
    button->setObjectName(QString::fromLatin1(name));
    button->setAutoDefault(false);
    row->addWidget(button);
    return button;
}

void AnimationWindow::BuildTable() {
    table_ = new QTableWidget(0, ColumnCount, &*dialog_);
    table_->setObjectName(QStringLiteral("animationTable"));
    table_->setHorizontalHeaderLabels({DesktopWorkspace::tr("What changes"), DesktopWorkspace::tr("From"),
                                       DesktopWorkspace::tr("To"), DesktopWorkspace::tr("Starts at"),
                                       DesktopWorkspace::tr("Ends at"), DesktopWorkspace::tr("Gentle"),
                                       DesktopWorkspace::tr("Axis")});
    table_->horizontalHeaderItem(Gentle)->setToolTip(DesktopWorkspace::tr("Starts and stops slowly"));
    table_->horizontalHeaderItem(Axis)->setToolTip(DesktopWorkspace::tr("Along which a part moves, or around which it turns"));
    table_->horizontalHeader()->setSectionResizeMode(What, QHeaderView::Stretch);
    table_->horizontalHeader()->moveSection(Axis, From);
    table_->setColumnWidth(Axis, 60);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setMinimumHeight(150);
    layout_->addWidget(table_, 1);
}

void AnimationWindow::BuildButtons() {
    auto* buttons = new QHBoxLayout;
    addAction_ = AddButton(buttons, "addAction", DesktopWorkspace::tr("Add"));
    removeButton_ = AddButton(buttons, "deleteAction", DesktopWorkspace::tr("Delete"));
    buttons->addStretch();
    size_ = new QComboBox(&*dialog_);
    size_->setObjectName(QStringLiteral("videoSize"));
    size_->setToolTip(DesktopWorkspace::tr("Size of the video in pixels"));
    for (const QSize& s : {QSize(1280, 720), QSize(1920, 1080), QSize(3840, 2160)}) {
        size_->addItem(DesktopWorkspace::tr("%1 × %2").arg(s.width()).arg(s.height()), s);
    }
    size_->setCurrentIndex(1);
    buttons->addWidget(size_);
    saveButton_ = AddButton(buttons, "saveVideo", DesktopWorkspace::tr("Save Video…"));
    closeButtons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &*dialog_);
    closeButtons_->button(QDialogButtonBox::Ok)->setAutoDefault(false);
    closeButtons_->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    buttons->addWidget(closeButtons_);
    layout_->addLayout(buttons);
}

void AnimationWindow::Say(const QString& text, bool isProblem) {
    message_->setStyleSheet(isProblem ? QStringLiteral("color: %1;").arg(CurrentTheme().error.name()) : QString());
    message_->setText(text);
}

QString AnimationWindow::Problem() {
    for (std::size_t i = 0; i < animation_.actions.size(); ++i) {
        if (const auto text = document::CheckAction(animation_.actions[i]); !text.empty()) {
            return DesktopWorkspace::tr("Row %1: %2").arg(i + 1).arg(QString::fromStdString(text));
        }
    }
    return {};
}

void AnimationWindow::Stop() {
    timer_.stop();
    playButton_->setText(DesktopWorkspace::tr("Play"));
}

void AnimationWindow::Show() {
    const double seconds = static_cast<double>(slider_->value()) / kFramesPerSecond;
    time_->setText(DesktopWorkspace::tr("%1 s").arg(seconds, 0, 'f', 1));
    const double ratio = picture_->devicePixelRatioF();
    QImage image = player_->At(seconds, static_cast<int>(kPreviewWidth * ratio), static_cast<int>(kPreviewHeight * ratio));
    if (image.isNull()) {
        Stop();
        picture_->clear();
        Say(player_->Error(), true);
        return;
    }
    image.setDevicePixelRatio(ratio);
    picture_->setPixmap(QPixmap::fromImage(image));
}

void AnimationWindow::Update() {
    Stop();
    const QString wrong = Problem();
    const bool good = wrong.isEmpty() && !animation_.actions.empty();
    for (QWidget* part : {static_cast<QWidget*>(playButton_), static_cast<QWidget*>(slider_), static_cast<QWidget*>(saveButton_)}) {
        part->setEnabled(good);
    }
    closeButtons_->button(QDialogButtonBox::Ok)->setEnabled(wrong.isEmpty());
    removeButton_->setEnabled(!animation_.actions.empty());
    Say(wrong, true);
    if (wrong.isEmpty()) {
        player_->SetAnimation(animation_);
        const QSignalBlocker quiet(slider_);
        slider_->setRange(0, static_cast<int>(std::ceil(document::DurationOf(animation_) * kFramesPerSecond)));
        Show();
    }
}

void AnimationWindow::Fill(int select) {
    table_->setRowCount(0);
    table_->setRowCount(static_cast<int>(animation_.actions.size()));
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto index = static_cast<std::size_t>(row);
        const auto& action = animation_.actions[index];
        auto* what = new QComboBox(table_);
        for (const auto& target : targets_) {
            what->addItem(target.text);
            if (target.kind == action.kind && target.id == action.target) {
                what->setCurrentIndex(what->count() - 1);
            }
        }
        table_->setCellWidget(row, What, what);
        const auto& now = targets_[static_cast<std::size_t>(what->currentIndex())];
        const auto number = [&](Column column, double AnimationAction::*value, const Target& target, double least) {
            auto* box = new ValueBox({}, table_);
            box->setRange(least, 1e6);
            box->setDecimals(3);
            ShowUnit(*box, target);
            box->setKeyboardTracking(false);
            box->setValue(action.*value);
            table_->setCellWidget(row, column, box);
            QObject::connect(box, &QDoubleSpinBox::valueChanged, &*dialog_, [this, index, value](double entered) {
                animation_.actions[index].*value = entered;
                Update();
            });
            return box;
        };
        auto* from = number(From, &AnimationAction::from, now, -1e6);
        auto* to = number(To, &AnimationAction::to, now, -1e6);
        Target seconds;
        seconds.unit = DesktopWorkspace::tr(" s");
        number(Start, &AnimationAction::start, seconds, 0.0);
        number(End, &AnimationAction::end, seconds, 0.0);
        auto* gentle = new QCheckBox(table_);
        gentle->setChecked(action.smooth);
        table_->setCellWidget(row, Gentle, gentle);
        QObject::connect(gentle, &QCheckBox::toggled, &*dialog_, [this, index](bool on) {
            animation_.actions[index].smooth = on;
            Update();
        });
        auto* axis = new QComboBox(table_);
        axis->addItems({QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")});
        axis->setCurrentIndex(std::clamp(action.axis, 0, 2));
        axis->setEnabled(document::HasAxis(action.kind));
        table_->setCellWidget(row, Axis, axis);
        QObject::connect(axis, &QComboBox::currentIndexChanged, &*dialog_, [this, index](int chosen) {
            animation_.actions[index].axis = chosen;
            Update();
        });
        QObject::connect(what, &QComboBox::currentIndexChanged, &*dialog_, [&, index, from, to, axis](int chosen) {
            const auto& target = targets_[static_cast<std::size_t>(chosen)];
            auto& changed = animation_.actions[index];
            changed.kind = target.kind;
            changed.target = target.id;
            axis->setEnabled(document::HasAxis(target.kind));
            changed.from = target.now;
            changed.to = target.then;
            for (const auto& [box, value] : {std::pair{from, target.now}, std::pair{to, target.then}}) {
                const QSignalBlocker quiet(box);
                ShowUnit(*box, target);
                box->setValue(value);
            }
            Update();
        });
    }
    table_->setCurrentCell(std::min(select, table_->rowCount() - 1), What);
    Update();
}

void AnimationWindow::ConnectInputs() {
    QObject::connect(addAction_, &QPushButton::clicked, &*dialog_, [&]() {
        AnimationAction action;
        if (!animation_.actions.empty()) { // It goes on after the last one.
            action.start = document::DurationOf(animation_);
            action.end = action.start + 5.0;
        }
        animation_.actions.push_back(action);
        Fill(static_cast<int>(animation_.actions.size()) - 1);
    });
    QObject::connect(removeButton_, &QPushButton::clicked, &*dialog_, [&]() {
        const int row = std::max(0, table_->currentRow());
        animation_.actions.erase(animation_.actions.begin() + row);
        Fill(row);
    });
    QObject::connect(slider_, &QSlider::valueChanged, &*dialog_, [&]() { Show(); });
    QObject::connect(slider_, &QSlider::sliderPressed, &*dialog_, [&]() { Stop(); });
    QObject::connect(playButton_, &QPushButton::clicked, &*dialog_, [this] { OnPlay(); });
    // Pictures that take too long are left out, so that the speed stays right.
    QObject::connect(&timer_, &QTimer::timeout, &*dialog_, [this] { OnTimerTimeout(); });
}

void AnimationWindow::OnPlay() {
    if (timer_.isActive()) {
        Stop();
        return;
    }
    if (slider_->value() == slider_->maximum()) {
        slider_->setValue(0);
    }
    startedAt_ = static_cast<double>(slider_->value()) / kFramesPerSecond;
    clock_.start();
    timer_.start();
    playButton_->setText(DesktopWorkspace::tr("Stop"));
}

void AnimationWindow::OnTimerTimeout() {
    const double seconds = startedAt_ + static_cast<double>(clock_.elapsed()) / 1000.0;
    const int frame = static_cast<int>(seconds * kFramesPerSecond);
    if (frame >= slider_->maximum()) {
        if (loop_->isChecked()) {
            startedAt_ = 0.0;
            clock_.restart();
            slider_->setValue(0);
            return;
        }
        Stop();
    }
    slider_->setValue(std::min(frame, slider_->maximum()));
}

void AnimationWindow::OnSave() {
    Stop();
    const QString videos = DesktopWorkspace::tr("Video (*.avi)");
    const QString pictures = DesktopWorkspace::tr("Numbered pictures (*.png)");
    QString chosen;
    const QString folder = workspace_.documentPath_.isEmpty() ? QString() : QFileInfo(workspace_.documentPath_).path() + QLatin1Char('/');
    QString file = files::SaveFileName(&*dialog_, DesktopWorkspace::tr("Save Video"),
                                       folder + DesktopWorkspace::tr("Animation") + QStringLiteral(".avi"),
                                       kCoreCanOpenPickedFiles ? videos + QStringLiteral(";;") + pictures : videos, &chosen);
    if (file.isEmpty()) {
        return;
    }
    const QString ending = QFileInfo(file).suffix().toLower();
    if (!IsFileAddress(file) && ending != QLatin1String("avi") && ending != QLatin1String("png")) {
        file += chosen == pictures ? QStringLiteral(".png") : QStringLiteral(".avi");
    }
    const QSize pixels = size_->currentData().toSize();
    QProgressDialog progress(DesktopWorkspace::tr("Drawing the pictures…"), DesktopWorkspace::tr("Cancel"), 0, 0, &*dialog_);
    progress.setObjectName(QStringLiteral("videoProgress"));
    progress.setWindowTitle(DesktopWorkspace::tr("Save Video"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setAutoReset(false);
    const auto saved = WritePickedFile(file, [&](const std::filesystem::path& path) {
        const QString trouble = player_->Save(QString::fromStdU16String(path.u16string()), pixels.width(), pixels.height(),
                                              kFramesPerSecond, [&](int done, int all) {
                                                  progress.setMaximum(all);
                                                  progress.setValue(done); // This also lets the window answer.
                                                  return !progress.wasCanceled();
                                              });
        // Nothing was written after a cancel either, so there is nothing to copy to the picked file.
        return trouble.isEmpty() && !progress.wasCanceled() ? kernel::Result<bool>::Success(true)
                                                            : kernel::Result<bool>::Failure(trouble.toStdString());
    });
    const QString wrong = QString::fromStdString(saved.error);
    const bool canceled = progress.wasCanceled();
    progress.reset();
    Say(!wrong.isEmpty() ? wrong : canceled ? DesktopWorkspace::tr("Nothing was saved.")
                                            : DesktopWorkspace::tr("Saved %1").arg(QFileInfo(file).fileName()),
        !wrong.isEmpty());
}

// The animation is edited in the window, with its own picture, and goes into the document with OK.
void DesktopWorkspace::OnShowAnimation() {
    if (session_.ListBodies().empty()) {
        Refuse(tr("There is nothing to animate yet. Add a body first."));
        return;
    }
    AnimationWindow(*this).Run();
}

} // namespace spark3d::ui::desktop
