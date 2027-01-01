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

// The animation is edited in the window, with its own picture, and goes into the document with OK.
void DesktopWorkspace::OnShowAnimation() {
    if (session_.ListBodies().empty()) {
        Refuse(tr("There is nothing to animate yet. Add a body first."));
        return;
    }

    using Kind = AnimationAction::Kind;
    const auto showUnit = [unit = Unit()](ValueBox& box, const Target& target) {
        target.isLength ? box.ShowAsLength(unit) : box.ShowAsNumber(target.unit);
    };
    std::vector<Target> targets{{Kind::TurnView, {}, tr("Turn the model"), 0.0, 360.0, tr("°")},
                                {Kind::ZoomView, {}, tr("Zoom"), 1.0, 2.0, tr("×")}};
    if (viewport::HasPartsToExplode(session_)) {
        targets.push_back({Kind::ExplodeView, {}, tr("Exploded view"), 0.0, 100.0, tr(" %")});
    }
    for (const auto& body : session_.ListBodies()) {
        const QString name = NameOfPart(body.id);
        const double size = std::max({body.bounds.SizeX(), body.bounds.SizeY(), body.bounds.SizeZ()});
        targets.push_back({Kind::MovePart, body.id, tr("Move %1").arg(name), 0.0, std::max(1.0, std::round(size)), {}, true});
        targets.push_back({Kind::TurnPart, body.id, tr("Turn %1").arg(name), 0.0, 90.0, tr("°")});
        targets.push_back({Kind::ShowPart, body.id, tr("Show or hide %1").arg(name), 100.0, 0.0, tr(" %")});
    }
    const ParameterUnits units(session_);
    for (const auto& p : session_.ListGlobalParameters()) {
        const auto kind = units.KindOf(p.name);
        targets.push_back({Kind::Parameter, p.name, tr("Parameter %1").arg(QString::fromStdString(p.name)), p.value,
                           p.value == 0.0 ? 10.0 : p.value * 1.5, kind == document::ValueKind::Angle ? units.Symbol(kind) : QString(),
                           kind == document::ValueKind::Length});
    }
#ifdef SPARK3D_HAS_ASSEMBLY
    const auto joints = session_.GetAssemblyState().joints;
    for (const auto& feature : session_.ListFeatures()) {
        const auto position = joints.find(feature.id);
        const auto kind = feature.parameters.find(document::param::kKind);
        if (position == joints.end() || kind == feature.parameters.end()) {
            continue;
        }
        const auto joint = static_cast<assembly::ConstraintKind>(static_cast<int>(kind->second));
        const QString name = QString::fromStdString(feature.name);
        if (assembly::CanTurn(joint)) {
            const double now = position->second.turnDeg;
            targets.push_back({Kind::TurnJoint, feature.id, tr("Turn %1").arg(name), now, now + 360.0, tr("°")});
        }
        if (assembly::CanSlide(joint)) {
            const double now = position->second.slide;
            targets.push_back({Kind::SlideJoint, feature.id, tr("Slide %1").arg(name), now, now + 20.0, {}, true});
        }
    }
#endif

    auto animation = CurrentAnimation();
    for (const auto& action : animation.actions) {
        if (std::none_of(targets.begin(), targets.end(), [&](const auto& t) { return t.kind == action.kind && t.id == action.target; })) {
            targets.push_back({action.kind, action.target, tr("Missing"), action.from, action.to, {}});
        }
    }
    if (animation.actions.empty()) {
        animation.actions.push_back({}); // One turn of the model
    }

    viewport::PictureOptions look;
    look.appearance = activeAppearanceId_.toStdString();
    look.looks = bodyLooks_;
    look.top = Rgb(CurrentTheme().canvasTop);
    look.bottom = Rgb(CurrentTheme().canvasBottom);
    if (viewport_) {
        look.camera = viewport_->CaptureCameraState();
        look.centerMark = viewport_->CenterMark();
    }
    look.exploded = ExplodedShifts();
    look.trails = exploded_.trails;
    look.hiddenBodies.assign(hiddenBodies_.begin(), hiddenBodies_.end());
    AnimationPlayer player(session_, look, exploded_.on ? 100.0 : 0.0);

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Animation"));
    dialog.setObjectName(QStringLiteral("animationDialog"));
    auto* layout = new QVBoxLayout(&dialog);

    auto* picture = new QLabel(&dialog);
    picture->setObjectName(QStringLiteral("animationPicture"));
    picture->setFixedSize(kPreviewWidth, kPreviewHeight);
    picture->setAlignment(Qt::AlignCenter);
    picture->setWordWrap(true);
    layout->addWidget(picture, 0, Qt::AlignHCenter);

    auto* controls = new QHBoxLayout;
    const auto addButton = [&](QHBoxLayout* row, const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        row->addWidget(button);
        return button;
    };
    auto* play = addButton(controls, "playAnimation", tr("Play"));
    auto* slider = new QSlider(Qt::Horizontal, &dialog);
    slider->setObjectName(QStringLiteral("animationTime"));
    controls->addWidget(slider, 1);
    auto* time = new QLabel(&dialog);
    controls->addWidget(time);
    auto* loop = new QCheckBox(tr("Repeat"), &dialog);
    loop->setObjectName(QStringLiteral("repeatAnimation"));
    controls->addWidget(loop);
    layout->addLayout(controls);

    enum Column { What, From, To, Start, End, Gentle, Axis, ColumnCount };
    auto* table = new QTableWidget(0, ColumnCount, &dialog);
    table->setObjectName(QStringLiteral("animationTable"));
    table->setHorizontalHeaderLabels({tr("What changes"), tr("From"), tr("To"), tr("Starts at"), tr("Ends at"), tr("Gentle"), tr("Axis")});
    table->horizontalHeaderItem(Gentle)->setToolTip(tr("Starts and stops slowly"));
    table->horizontalHeaderItem(Axis)->setToolTip(tr("Along which a part moves, or around which it turns"));
    table->horizontalHeader()->setSectionResizeMode(What, QHeaderView::Stretch);
    table->horizontalHeader()->moveSection(Axis, From);
    table->setColumnWidth(Axis, 60);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setMinimumHeight(150);
    layout->addWidget(table, 1);

    auto* message = new QLabel(&dialog);
    message->setObjectName(QStringLiteral("animationMessage"));
    message->setWordWrap(true);
    layout->addWidget(message);

    auto* buttons = new QHBoxLayout;
    auto* add = addButton(buttons, "addAction", tr("Add"));
    auto* remove = addButton(buttons, "deleteAction", tr("Delete"));
    buttons->addStretch();
    auto* size = new QComboBox(&dialog);
    size->setObjectName(QStringLiteral("videoSize"));
    size->setToolTip(tr("Size of the video in pixels"));
    for (const QSize& s : {QSize(1280, 720), QSize(1920, 1080), QSize(3840, 2160)}) {
        size->addItem(tr("%1 × %2").arg(s.width()).arg(s.height()), s);
    }
    size->setCurrentIndex(1);
    buttons->addWidget(size);
    auto* save = addButton(buttons, "saveVideo", tr("Save Video…"));
    auto* close = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    close->button(QDialogButtonBox::Ok)->setAutoDefault(false);
    close->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    const auto say = [&](const QString& text, bool isProblem) {
        message->setStyleSheet(isProblem ? QStringLiteral("color: %1;").arg(CurrentTheme().error.name()) : QString());
        message->setText(text);
    };
    const auto problem = [&]() -> QString {
        for (std::size_t i = 0; i < animation.actions.size(); ++i) {
            if (const auto text = document::CheckAction(animation.actions[i]); !text.empty()) {
                return tr("Row %1: %2").arg(i + 1).arg(QString::fromStdString(text));
            }
        }
        return {};
    };

    QTimer timer;
    timer.setInterval(1000 / kFramesPerSecond);
    QElapsedTimer clock;
    double startedAt = 0.0;
    const auto stop = [&]() {
        timer.stop();
        play->setText(tr("Play"));
    };
    const auto show = [&]() {
        const double seconds = static_cast<double>(slider->value()) / kFramesPerSecond;
        time->setText(tr("%1 s").arg(seconds, 0, 'f', 1));
        const double ratio = picture->devicePixelRatioF();
        QImage image = player.At(seconds, static_cast<int>(kPreviewWidth * ratio), static_cast<int>(kPreviewHeight * ratio));
        if (image.isNull()) {
            stop();
            picture->clear();
            say(player.Error(), true);
            return;
        }
        image.setDevicePixelRatio(ratio);
        picture->setPixmap(QPixmap::fromImage(image));
    };
    // After every change in the table
    const auto update = [&]() {
        stop();
        const QString wrong = problem();
        const bool good = wrong.isEmpty() && !animation.actions.empty();
        for (QWidget* part : {static_cast<QWidget*>(play), static_cast<QWidget*>(slider), static_cast<QWidget*>(save)}) {
            part->setEnabled(good);
        }
        close->button(QDialogButtonBox::Ok)->setEnabled(wrong.isEmpty());
        remove->setEnabled(!animation.actions.empty());
        say(wrong, true);
        if (wrong.isEmpty()) {
            player.SetAnimation(animation);
            const QSignalBlocker quiet(slider);
            slider->setRange(0, static_cast<int>(std::ceil(document::DurationOf(animation) * kFramesPerSecond)));
            show();
        }
    };

    const auto fill = [&](int select) {
        table->setRowCount(0);
        table->setRowCount(static_cast<int>(animation.actions.size()));
        for (int row = 0; row < table->rowCount(); ++row) {
            const auto index = static_cast<std::size_t>(row);
            const auto& action = animation.actions[index];
            auto* what = new QComboBox(table);
            for (const auto& target : targets) {
                what->addItem(target.text);
                if (target.kind == action.kind && target.id == action.target) {
                    what->setCurrentIndex(what->count() - 1);
                }
            }
            table->setCellWidget(row, What, what);
            const auto& now = targets[static_cast<std::size_t>(what->currentIndex())];
            const auto number = [&](Column column, double AnimationAction::*value, const Target& target, double least) {
                auto* box = new ValueBox({}, table);
                box->setRange(least, 1e6);
                box->setDecimals(3);
                showUnit(*box, target);
                box->setKeyboardTracking(false);
                box->setValue(action.*value);
                table->setCellWidget(row, column, box);
                connect(box, &QDoubleSpinBox::valueChanged, &dialog, [&animation, &update, index, value](double entered) {
                    animation.actions[index].*value = entered;
                    update();
                });
                return box;
            };
            auto* from = number(From, &AnimationAction::from, now, -1e6);
            auto* to = number(To, &AnimationAction::to, now, -1e6);
            Target seconds;
            seconds.unit = tr(" s");
            number(Start, &AnimationAction::start, seconds, 0.0);
            number(End, &AnimationAction::end, seconds, 0.0);
            auto* gentle = new QCheckBox(table);
            gentle->setChecked(action.smooth);
            table->setCellWidget(row, Gentle, gentle);
            connect(gentle, &QCheckBox::toggled, &dialog, [&animation, &update, index](bool on) {
                animation.actions[index].smooth = on;
                update();
            });
            auto* axis = new QComboBox(table);
            axis->addItems({QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")});
            axis->setCurrentIndex(std::clamp(action.axis, 0, 2));
            axis->setEnabled(document::HasAxis(action.kind));
            table->setCellWidget(row, Axis, axis);
            connect(axis, &QComboBox::currentIndexChanged, &dialog, [&animation, &update, index](int chosen) {
                animation.actions[index].axis = chosen;
                update();
            });
            connect(what, &QComboBox::currentIndexChanged, &dialog, [&, index, from, to, axis](int chosen) {
                const auto& target = targets[static_cast<std::size_t>(chosen)];
                auto& changed = animation.actions[index];
                changed.kind = target.kind;
                changed.target = target.id;
                axis->setEnabled(document::HasAxis(target.kind));
                changed.from = target.now;
                changed.to = target.then;
                for (const auto& [box, value] : {std::pair{from, target.now}, std::pair{to, target.then}}) {
                    const QSignalBlocker quiet(box);
                    showUnit(*box, target);
                    box->setValue(value);
                }
                update();
            });
        }
        table->setCurrentCell(std::min(select, table->rowCount() - 1), What);
        update();
    };

    connect(add, &QPushButton::clicked, &dialog, [&]() {
        AnimationAction action;
        if (!animation.actions.empty()) { // It goes on after the last one.
            action.start = document::DurationOf(animation);
            action.end = action.start + 5.0;
        }
        animation.actions.push_back(action);
        fill(static_cast<int>(animation.actions.size()) - 1);
    });
    connect(remove, &QPushButton::clicked, &dialog, [&]() {
        const int row = std::max(0, table->currentRow());
        animation.actions.erase(animation.actions.begin() + row);
        fill(row);
    });
    connect(slider, &QSlider::valueChanged, &dialog, [&]() { show(); });
    connect(slider, &QSlider::sliderPressed, &dialog, [&]() { stop(); });
    connect(play, &QPushButton::clicked, &dialog, [&]() {
        if (timer.isActive()) {
            stop();
            return;
        }
        if (slider->value() == slider->maximum()) {
            slider->setValue(0);
        }
        startedAt = static_cast<double>(slider->value()) / kFramesPerSecond;
        clock.start();
        timer.start();
        play->setText(tr("Stop"));
    });
    // Pictures that take too long are left out, so that the speed stays right.
    connect(&timer, &QTimer::timeout, &dialog, [&]() {
        const double seconds = startedAt + static_cast<double>(clock.elapsed()) / 1000.0;
        const int frame = static_cast<int>(seconds * kFramesPerSecond);
        if (frame >= slider->maximum()) {
            if (loop->isChecked()) {
                startedAt = 0.0;
                clock.restart();
                slider->setValue(0);
                return;
            }
            stop();
        }
        slider->setValue(std::min(frame, slider->maximum()));
    });
    connect(save, &QPushButton::clicked, &dialog, [&]() {
        stop();
        const QString videos = tr("Video (*.avi)");
        const QString pictures = tr("Numbered pictures (*.png)");
        QString chosen;
        const QString folder = documentPath_.isEmpty() ? QString() : QFileInfo(documentPath_).path() + QLatin1Char('/');
        QString file = files::SaveFileName(&dialog, tr("Save Video"), folder + tr("Animation") + QStringLiteral(".avi"),
                                           kCoreCanOpenPickedFiles ? videos + QStringLiteral(";;") + pictures : videos, &chosen);
        if (file.isEmpty()) {
            return;
        }
        const QString ending = QFileInfo(file).suffix().toLower();
        if (!IsFileAddress(file) && ending != QLatin1String("avi") && ending != QLatin1String("png")) {
            file += chosen == pictures ? QStringLiteral(".png") : QStringLiteral(".avi");
        }
        const QSize pixels = size->currentData().toSize();
        QProgressDialog progress(tr("Drawing the pictures…"), tr("Cancel"), 0, 0, &dialog);
        progress.setObjectName(QStringLiteral("videoProgress"));
        progress.setWindowTitle(tr("Save Video"));
        progress.setWindowModality(Qt::WindowModal);
        progress.setAutoReset(false);
        const auto saved = WritePickedFile(file, [&](const std::filesystem::path& path) {
            const QString trouble = player.Save(QString::fromStdU16String(path.u16string()), pixels.width(), pixels.height(), kFramesPerSecond, [&](int done, int all) {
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
        say(!wrong.isEmpty() ? wrong : canceled ? tr("Nothing was saved.") : tr("Saved %1").arg(QFileInfo(file).fileName()), !wrong.isEmpty());
    });
    connect(close, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(close, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    fill(0);
    const bool accepted = dialog.exec() == QDialog::Accepted;
    timer.stop();
    if (accepted && animation != CurrentAnimation()) {
        StoreAnimation(animation);
    }
}

} // namespace spark3d::ui::desktop
