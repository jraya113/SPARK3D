// Lighter shapes for the body of a stress study: the panel that asks for them, and the window that
// shows them side by side.
#include "simulation.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/simulation/optimize_shape.hpp"
#include "spark3d/viewport/compare_view.hpp"
#include "theme.hpp"
#ifdef SPARK3D_HAS_IO
#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "spark3d/io/io_pipeline.hpp"
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <set>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

using simulation::StudyKind;

namespace {

constexpr std::array kDetail{12000, 40000, 120000}; // Cubes in the body

QString Percent(double share) { return QStringLiteral("%1 %").arg(QLocale().toString(100.0 * share, 'f', 0)); }

viewport::ResultSurface Plain(const kernel::Triangles& mesh) {
    viewport::ResultSurface out;
    out.isPlain = true;
    out.points = mesh.points;
    out.values.assign(mesh.points.size(), 0.0);
    out.triangles.reserve(mesh.corners.size());
    for (const auto& t : mesh.corners) {
        out.triangles.push_back({static_cast<int>(t[0]), static_cast<int>(t[1]), static_cast<int>(t[2])});
    }
    return out;
}

#ifdef SPARK3D_HAS_IO
void SaveShape(QWidget& window, const QString& name, const kernel::Triangles& surface, QLabel& message) {
    const QString file = files::SaveFileName(&window, Simulation::tr("Save Lighter Shape"), name + QStringLiteral(".stl"), Simulation::tr("STL Files (*.stl)"));
    if (file.isEmpty()) {
        return;
    }
    const auto mesh = kernel::MakeMeshShape(surface);
    const auto saved = mesh ? WritePickedFile(file, [&mesh](const std::filesystem::path& path) { return io::IoPipeline::ExportStl(mesh.value, path); })
                            : kernel::Result<bool>::Failure(mesh.error);
    message.setText(saved ? Simulation::tr("Saved %1.").arg(ShownFile(file)) : Simulation::tr("%1 could not be written: %2").arg(ShownFile(file), QString::fromStdString(saved.error)));
}
#endif

} // namespace

void Simulation::OnLighterShapes() {
    const auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (study->kind != StudyKind::Stress || !study->others.empty()) {
        workspace_.Refuse(tr("This needs a stress study of one body, with the supports and loads that the part has to carry."));
        return;
    }
    if (const auto missing = simulation::MissingInput(*study); !missing.empty()) {
        workspace_.Refuse(tr("%1.").arg(QString::fromStdString(missing)));
        return;
    }
    simulation::ShapeOptions options;
    {
        ParameterDialog panel(tr("Lighter Shapes"), &workspace_);
        auto* faces = AddFaces(panel, *study, {}, false, true);
        panel.AddNote(QStringLiteral("keptNote"))->setText(tr("Faces with supports and loads stay. Pick others that must stay as well."));
        auto* most = panel.AddNumber(QStringLiteral("mostMaterial"), tr("Most material:"), tr(" %"), 60.0, 10.0, 90.0, 0);
        auto* least = panel.AddNumber(QStringLiteral("leastMaterial"), tr("Least material:"), tr(" %"), 30.0, 10.0, 90.0, 0);
        auto* count = panel.AddCount(QStringLiteral("shapeCount"), tr("Number of shapes:"), 3, 1, 4);
        auto* cut = panel.AddChoice(QStringLiteral("cutDirection"), tr("Made by:"),
                                    {tr("3D printing, any shape"), tr("Cutting straight through along X"), tr("Cutting straight through along Y"),
                                     tr("Cutting straight through along Z")});
        auto* mirror = panel.AddChoice(QStringLiteral("mirrorDirection"), tr("Same on both sides:"),
                                       {tr("Not needed"), tr("Left and right (X)"), tr("Front and back (Y)"), tr("Top and bottom (Z)")});
        auto* thinnest = panel.AddLength(QStringLiteral("thinnestRib"), tr("Thinnest rib:"), 0.0, 0.0, 1.0e5);
        auto* detail = panel.AddChoice(QStringLiteral("shapeDetail"), tr("Detail:"), {tr("Coarse, for a first look"), tr("Medium"), tr("Fine, takes many minutes")});
        detail->setCurrentIndex(1);
        panel.AddNote(QStringLiteral("shapeNote"))->setText(tr("Medium takes a minute or two for each shape. A thinnest rib of 0 follows from the detail."));
        panel.SetCheck([&]() {
            return least->value() > most->value() ? tr("The least material must not be more than the most.") : FacesProblem(*study, *faces);
        });
        Follow(panel, [&study]() { return *study; });
        const bool accepted = panel.Run();
        options.keptFaces = FaceKeys(*study, *faces);
        options.shares.clear();
        for (int i = 0; i < count->value(); ++i) {
            const double step = count->value() > 1 ? static_cast<double>(i) / (count->value() - 1) : 0.0;
            options.shares.push_back(0.01 * (most->value() + step * (least->value() - most->value())));
        }
        options.through = cut->currentIndex() - 1;
        if (mirror->currentIndex() > 0) {
            options.mirrored.at(static_cast<std::size_t>(mirror->currentIndex() - 1)) = true;
        }
        options.thinnest = thinnest->value();
        options.cells = kDetail.at(static_cast<std::size_t>(std::max(0, detail->currentIndex())));
        EndPanel();
        if (!accepted) {
            return;
        }
    }
    auto request = RequestFor(*study);
    if (!request) {
        return;
    }
    for (const auto& key : options.keptFaces) {
        if (const auto index = FaceIndex(*study, key)) {
            request->faceIndices[key] = *index;
        }
    }
    std::atomic<bool> cancelled = false;
    std::atomic<int> shape = -1;
    std::atomic<int> done = 0; // Percent
    request->cancel = &cancelled;
    options.onProgress = [&shape, &done](std::size_t now, double part) {
        shape = static_cast<int>(now);
        done = static_cast<int>(100.0 * part);
    };
    auto work = std::async(std::launch::async, [&]() { return simulation::OptimizeShape(*request, options); });
    ShowProgress(
        tr("Lighter Shapes"), cancelled, [&work]() { return work.wait_for(std::chrono::seconds(0)) == std::future_status::ready; },
        [&]() {
            return shape < 0 ? tr("Dividing the body into small cubes…")
                             : tr("Shape %1 of %2: %3 % done").arg(shape.load() + 1).arg(options.shares.size()).arg(done.load());
        });
    const auto found = work.get();
    if (!found) {
        workspace_.Refuse(found.error.empty() ? tr("The calculation was cancelled.") : tr("%1.").arg(QString::fromStdString(found.error)));
        return;
    }
    workspace_.ClearError();
    ShowLighterShapes(*study, found.value);
}

/// The window with the lighter shapes that were found
class ShapeWindow {
public:
    ShapeWindow(Simulation& workspace, const Simulation::Study& study, const simulation::LighterShapes& found, int count,
                const QString& name)
        : workspace_(workspace), study_(study), found_(found), count_(count), name_(name) {}

    void Run();

private:
    void BuildTable();
    void BuildButtons();
    void OnAddShape();

    Simulation& workspace_;
    const Simulation::Study& study_;
    const simulation::LighterShapes& found_;
    int count_;
    const QString& name_;
    QDialog window_{&workspace_.workspace_};
    QVBoxLayout* column_ = nullptr;
    viewport::CompareView* view_ = nullptr;
    QStringList titles_;
    QComboBox* choice_ = nullptr;
    QCheckBox* hide_ = nullptr;
    QPushButton* add_ = nullptr;
    QLabel* message_ = nullptr;
    std::set<int> added_;
};

void ShapeWindow::Run() {
    window_.setObjectName(QStringLiteral("shapesWindow"));
    window_.setWindowTitle(QObject::tr("Lighter Shapes of %1").arg(name_));
    window_.resize(std::min(1300, std::max(700, workspace_.workspace_.width() - 60)),
                   std::min(800, std::max(480, workspace_.workspace_.height() - 60)));
    column_ = new QVBoxLayout(&window_);
    view_ = new viewport::CompareView(count_, &window_);
    view_->setObjectName(QStringLiteral("shapesView"));
    view_->setMinimumHeight(260);
    view_->SetBackground(CurrentTheme().canvasTop, CurrentTheme().canvasBottom);
    column_->addWidget(view_, 3);

    BuildTable();

    BuildButtons();

    QObject::connect(choice_, &QComboBox::currentIndexChanged, &window_, [&](int now) { add_->setEnabled(!added_.contains(now)); });
    QObject::connect(add_, &QPushButton::clicked, &window_, [this] { OnAddShape(); });
    window_.exec();
    if (!added_.empty()) {
        const QSignalBlocker quiet(workspace_.show_);
        workspace_.show_->setChecked(false); // The results would hide the new shape.
        workspace_.UpdateView();
        emit workspace_.workspace_.StatusMessage(
            QObject::tr("The lighter shape is a mesh. To check it with a study or to change it, use Convert to Solid first."));
    }
}

void ShapeWindow::BuildTable() {
    auto* table = new QTableWidget(&window_);
    table->setObjectName(QStringLiteral("shapesTable"));
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->hide();
    table->setColumnCount(count_ + 2);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    column_->addWidget(table, 1);
    titles_ = QStringList{QObject::tr("Result"), name_};
    const auto grams = [](double kg) { return QObject::tr("%1 g").arg(QString::fromStdString(simulation::NumberText(1000.0 * kg))); };
    const auto safety = [](double value) {
        return value <= 0.0 ? QObject::tr("Not known") : value >= simulation::kMaxSafety ? QObject::tr("%1 or more").arg(simulation::kMaxSafety)
                                                                                         : QLocale().toString(value, 'f', 1);
    };
    const bool hasMass = found_.massBefore > 0.0;
    std::vector<QStringList> rows{{QObject::tr("Weight"), hasMass ? grams(found_.massBefore) : QObject::tr("Not known")},
                                  {QObject::tr("Weight, compared"), Percent(1.0)},
                                  {QObject::tr("Stiffness, compared"), Percent(1.0)},
                                  {QObject::tr("Safety factor, estimated"), safety(found_.safetyBefore)},
                                  {QObject::tr("Closed spaces inside"), QString()}};
    for (int i = 0; i < count_; ++i) {
        const auto& shape = found_.shapes[static_cast<std::size_t>(i)];
        titles_ << QObject::tr("Shape %1").arg(i + 1);
        rows[0] << (hasMass ? grams(shape.massKg) : QObject::tr("Not known"));
        rows[1] << Percent(hasMass ? shape.massKg / found_.massBefore : shape.share);
        rows[2] << Percent(shape.stiffness);
        rows[3] << safety(shape.safety);
        rows[4] << (shape.hollow ? QObject::tr("Yes, only for 3D printing") : QObject::tr("None"));
        view_->ShowResult(i, Plain(shape.surface));
    }
    table->setHorizontalHeaderLabels(titles_);
    table->setRowCount(static_cast<int>(rows.size()));
    for (int r = 0; r < table->rowCount(); ++r) {
        for (int c = 0; c < rows[static_cast<std::size_t>(r)].size(); ++c) {
            table->setItem(r, c, new QTableWidgetItem(rows[static_cast<std::size_t>(r)][c]));
        }
    }
    view_->FitAll();
}

void ShapeWindow::BuildButtons() {
    auto* note = new QLabel(&window_);
    note->setObjectName(QStringLiteral("shapesNote"));
    note->setWordWrap(true);
    QStringList notes;
    for (const auto& warning : found_.warnings) {
        notes << QObject::tr("%1.").arg(QString::fromStdString(warning));
    }
    notes << QObject::tr("The safety factor is an estimate. Check the shape that you choose before you rely on it.");
    note->setText(notes.join(QLatin1Char(' ')));
    column_->addWidget(note);

    auto* line = new QHBoxLayout;
    choice_ = new QComboBox(&window_);
    choice_->setObjectName(QStringLiteral("shapeChoice"));
    for (int i = 0; i < count_; ++i) {
        choice_->addItem(titles_[i + 2]);
    }
    hide_ = new QCheckBox(QObject::tr("Hide %1").arg(name_), &window_);
    hide_->setObjectName(QStringLiteral("hideOriginal"));
    hide_->setChecked(true);
    add_ = new QPushButton(QObject::tr("Add to Document"), &window_);
    add_->setObjectName(QStringLiteral("addShapeButton"));
#ifdef SPARK3D_HAS_IO
    auto* save = new QPushButton(QObject::tr("Save as STL…"), &window_);
    save->setObjectName(QStringLiteral("saveShapeButton"));
#endif
    message_ = new QLabel(&window_);
    message_->setObjectName(QStringLiteral("shapesMessage"));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &window_);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &window_, &QDialog::reject);
    line->addWidget(choice_);
    line->addWidget(add_);
#ifdef SPARK3D_HAS_IO
    line->addWidget(save);
    QObject::connect(save, &QPushButton::clicked, &window_, [&]() {
        const int chosen = choice_->currentIndex();
        const auto& shape = found_.shapes.at(static_cast<std::size_t>(chosen));
        SaveShape(window_, QObject::tr("%1, %2").arg(name_, titles_[chosen + 2]), shape.surface, *message_);
    });
#endif
    line->addWidget(hide_);
    line->addWidget(message_, 1);
    line->addWidget(buttons);
    column_->addLayout(line);
}

void ShapeWindow::OnAddShape() {
    const int chosen = choice_->currentIndex();
    const auto& shape = found_.shapes.at(static_cast<std::size_t>(chosen));
    const auto mesh = kernel::MakeMeshShape(shape.surface);
    auto changed = document::CommandResult::Failure("Lighter Shapes", mesh.error);
    if (mesh) {
        const auto body = document::MakeImportedBody(QObject::tr("%1, %2").arg(name_, Percent(shape.share)).toStdString(), mesh.value);
        changed = body ? workspace_.workspace_.session_.AddFeatures({body.value}) : document::CommandResult::Failure("Lighter Shapes", body.error);
    }
    if (!changed.ok) {
        message_->setText(QObject::tr("%1 was not added. %2").arg(titles_[chosen + 2], QString::fromStdString(changed.error)));
        return;
    }
    added_.insert(chosen);
    add_->setEnabled(false);
    emit workspace_.workspace_.DocumentMutated();
    if (hide_->isChecked()) {
        workspace_.workspace_.HideBodies({study_.bodyId});
    }
    message_->setText(QObject::tr("%1 is now a body of the document.").arg(titles_[chosen + 2]));
}

void Simulation::ShowLighterShapes(const Study& study, const simulation::LighterShapes& found) {
    const int count = static_cast<int>(found.shapes.size());
    const QString name = workspace_.NameOfPart(study.bodyId);
    ShapeWindow(*this, study, found, count, name).Run();
}

} // namespace spark3d::ui::desktop
