#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "code_editor.hpp"
#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "settings.hpp"
#include "theme.hpp"

#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/services/scripting/script_runner.hpp"
#include "spark3d/ui/files/picked_address.hpp"

#include <QCloseEvent>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QThread>
#include <QVBoxLayout>

#include <memory>

namespace spark3d::ui::desktop {

namespace {

using services::scripting::ScriptResult;
using services::scripting::ScriptRunner;

constexpr qint64 kLargestScript = 4 * 1024 * 1024;
constexpr int kMostOutputLines = 5000;
constexpr uint kStackSize = 16U * 1024U * 1024U; // Open CASCADE needs more than a thread gets on Windows
const QString kLastScript = QStringLiteral("script/text");

const char* const kPlateExample = R"(// A plate with a row of holes. The sizes stay editable as parameters.
model.setParameters({ length: 120, width: 40, thick: 6 });

const outline = model.sketch("XY", {
    kind: "rectangle", center: [0, 0], width: "length", height: "width"
});
const plate = model.extrude(outline, "thick").body;

for (let x = -45; x <= 45; x += 30) {
    model.hole(plate.face("top"), 8, { at: [x, 0, 6] });
}

const corners = plate.edges(e => e.kind === "line" && Math.abs(e.end[2] - e.start[2]) > 1);
model.fillet(corners, 5);
print("Volume in mm³:", plate.volume.toFixed(0));
)";

const char* const kGearExample = R"(// A spur gear. The sides of the teeth are true involutes.
const teeth = 20, module = 2, thickness = 10, bore = 8;
const pressureAngle = 20 * Math.PI / 180;

const pitch = module * teeth / 2;
const base = pitch * Math.cos(pressureAngle);
const outer = pitch + module;
const root = pitch - 1.25 * module;

const at = (radius, angle) => [radius * Math.cos(angle), radius * Math.sin(angle)];
const involute = radius => {
    const t = Math.sqrt(Math.max(0, (radius / base) ** 2 - 1));
    return t - Math.atan(t);
};
// Half of the angle that a tooth takes at this radius.
const half = radius => Math.PI / (2 * teeth) + involute(pitch) - involute(Math.max(radius, base));

const steps = 5, points = [];
for (let i = 0; i < teeth; ++i) {
    const middle = 2 * Math.PI * i / teeth;
    points.push(at(root, middle - half(base)));
    for (let s = 0; s <= steps; ++s) {
        const r = Math.max(base, root) + (outer - Math.max(base, root)) * s / steps;
        points.push(at(r, middle - half(r)));
    }
    for (let s = steps; s >= 0; --s) {
        const r = Math.max(base, root) + (outer - Math.max(base, root)) * s / steps;
        points.push(at(r, middle + half(r)));
    }
    points.push(at(root, middle + half(base)));
}
const outline = model.sketch("XY", { kind: "polyline", points: points, closed: true });
const gear = model.extrude(outline, thickness, { name: "Gear" }).body;
model.hole(gear.face("top"), bore, { at: [0, 0, thickness] });
print("Gear with", teeth, "teeth, outer diameter", 2 * outer, "mm");
)";

const char* const kListExample = R"(// Lists what the part is made of, and changes nothing.
for (const p of model.parameters()) {
    print(p.name, "=", p.formula, "=", p.value);
}
for (const f of model.features()) {
    print(f.fields.type, "-", f.name);
}
for (const body of model.bodies()) {
    print(body, "is", body.size.join(" x "), "mm, with", body.faces().length, "faces");
}
)";

/// Stays open while a script runs, because the script works on a copy of the document as it is now.
class ScriptDialog final : public QDialog {
public:
    using QDialog::QDialog;
    bool running = false;

    void reject() override {
        if (!running) {
            QDialog::reject();
        }
    }

protected:
    void closeEvent(QCloseEvent* event) override {
        if (running) {
            event->ignore();
            return;
        }
        QDialog::closeEvent(event);
    }
};

} // namespace

/// The window for scripts
class ScriptWindow {
public:
    explicit ScriptWindow(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    void BuildEditor();
    void Say(const QString& text, bool isProblem = false);
    void BuildButtons();
    void BuildExamples();
    void Update();
    void OnFromPart();
    void OnOpen();
    void OnSave();
    void OnRun();

    DesktopWorkspace& workspace_;
    ScriptDialog dialog_{&workspace_};
    QVBoxLayout* layout_ = nullptr;
    CodeEditor* editor_ = nullptr;
    QPlainTextEdit* output_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* createButton_ = nullptr;
    QPushButton* openButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QPushButton* runButton_ = nullptr;
    QPushButton* stopButton_ = nullptr;
    QPushButton* close_ = nullptr;
    QAction* fromPart_ = nullptr;
    ScriptRunner runner_;
    QString filter_;
    std::unique_ptr<document::ICommandSession> copy_;
    std::unique_ptr<QThread> thread_;
    ScriptResult result_;
};

void ScriptWindow::Run() {
    dialog_.setWindowTitle(DesktopWorkspace::tr("Scripts"));
    dialog_.setObjectName(QStringLiteral("scriptDialog"));
    dialog_.resize(900, 640);
    layout_ = new QVBoxLayout(&dialog_);

    BuildEditor();

    message_ = new QLabel(&dialog_);
    message_->setObjectName(QStringLiteral("scriptMessage"));
    message_->setWordWrap(true);
    layout_->addWidget(message_);

    BuildButtons();

    BuildExamples();

    QObject::connect(editor_, &QPlainTextEdit::textChanged, &dialog_, [this]() { Update(); });
    QObject::connect(fromPart_, &QAction::triggered, &dialog_, [this] { OnFromPart(); });
    filter_ = DesktopWorkspace::tr("Scripts (*.js)");
    QObject::connect(openButton_, &QPushButton::clicked, &dialog_, [this] { OnOpen(); });
    QObject::connect(saveButton_, &QPushButton::clicked, &dialog_, [this] { OnSave(); });

    QObject::connect(runButton_, &QPushButton::clicked, &dialog_, [this] { OnRun(); });
    QObject::connect(stopButton_, &QPushButton::clicked, &dialog_, [&]() { runner_.Stop(); });
    QObject::connect(close_, &QPushButton::clicked, &dialog_, &QDialog::close);

    Update();
    dialog_.exec();
    if (thread_) {
        thread_->wait();
    }
    Settings().setValue(kLastScript, editor_->toPlainText());
}

void ScriptWindow::BuildEditor() {
    auto* parts = new QSplitter(Qt::Vertical, &dialog_);
    editor_ = new CodeEditor(ScriptRunner::Keywords(), ScriptRunner::ModelFunctions(), parts);
    editor_->setObjectName(QStringLiteral("scriptText"));
    editor_->setPlaceholderText(DesktopWorkspace::tr("model.box(60, 40, 5);"));
    editor_->setPlainText(Settings().value(kLastScript).toString());
    output_ = new QPlainTextEdit(parts);
    output_->setObjectName(QStringLiteral("scriptOutput"));
    output_->setReadOnly(true);
    output_->setMaximumBlockCount(kMostOutputLines);
    output_->setPlaceholderText(DesktopWorkspace::tr("What the script prints appears here."));
    parts->setStretchFactor(0, 4);
    parts->setStretchFactor(1, 1);
    layout_->addWidget(parts, 1);
}

void ScriptWindow::Say(const QString& text, bool isProblem) {
    message_->setStyleSheet(isProblem ? QStringLiteral("color: %1;").arg(CurrentTheme().error.name()) : QString());
    message_->setText(text);
}

void ScriptWindow::BuildButtons() {
    auto* buttons = new QHBoxLayout;
    const auto addButton = [&](const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog_);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        buttons->addWidget(button);
        return button;
    };
    createButton_ = addButton("newScript", DesktopWorkspace::tr("New"));
    openButton_ = addButton("openScript", DesktopWorkspace::tr("Open..."));
    saveButton_ = addButton("saveScript", DesktopWorkspace::tr("Save As..."));
    buttons->addStretch();
    runButton_ = addButton("runScript", DesktopWorkspace::tr("Run"));
    stopButton_ = addButton("stopScript", DesktopWorkspace::tr("Stop"));
    close_ = addButton("closeScripts", DesktopWorkspace::tr("Close"));
    layout_->addLayout(buttons);
}

void ScriptWindow::BuildExamples() {
    auto* menu = new QMenu(createButton_);
    const auto addExample = [&](const QString& label, const QString& text) {
        // As an edit, so that undo brings the earlier text back.
        menu->addAction(label, &dialog_, [this, editor = editor_, text]() {
            editor->selectAll();
            editor->insertPlainText(text);
            editor->GoToLine(1);
        });
    };
    addExample(DesktopWorkspace::tr("Empty Script"), QString());
    addExample(DesktopWorkspace::tr("Example: Plate with Holes"), QString::fromUtf8(kPlateExample));
    addExample(DesktopWorkspace::tr("Example: Gear"), QString::fromUtf8(kGearExample));
    addExample(DesktopWorkspace::tr("Example: List the Part"), QString::fromUtf8(kListExample));
    menu->addSeparator();
    fromPart_ = menu->addAction(DesktopWorkspace::tr("From This Part"));
    fromPart_->setObjectName(QStringLiteral("scriptFromPart"));
    createButton_->setMenu(menu);
}

void ScriptWindow::Update() {
    for (QWidget* part : {static_cast<QWidget*>(createButton_), static_cast<QWidget*>(openButton_),
                          static_cast<QWidget*>(saveButton_), static_cast<QWidget*>(close_)}) {
        part->setEnabled(!dialog_.running);
    }
    editor_->setReadOnly(dialog_.running);
    runButton_->setEnabled(!dialog_.running && !editor_->toPlainText().trimmed().isEmpty());
    stopButton_->setEnabled(dialog_.running);
}

void ScriptWindow::OnFromPart() {
    const auto script = services::automation::ModelApi(workspace_.session_).WriteScript();
    if (!script) {
        Say(QString::fromStdString(script.error), true);
        return;
    }
    editor_->selectAll();
    editor_->insertPlainText(QString::fromStdString(script.value));
    editor_->GoToLine(1);
}

void ScriptWindow::OnOpen() {
    const QString path = files::OpenFileName(&dialog_, DesktopWorkspace::tr("Open Script"), {}, filter_);
    if (path.isEmpty()) {
        return;
    }
    picked::File file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kLargestScript) {
        Say(DesktopWorkspace::tr("Cannot open %1").arg(NameWithEnding(path)), true);
        return;
    }
    editor_->setPlainText(QString::fromUtf8(file.readAll()));
    Say(NameWithEnding(path));
}

void ScriptWindow::OnSave() {
    QString path = files::SaveFileName(
        &dialog_, DesktopWorkspace::tr("Save Script"),
        kCoreCanOpenPickedFiles ? QString() : DesktopWorkspace::tr("Script") + QStringLiteral(".js"), filter_);
    if (path.isEmpty()) {
        return;
    }
    if (!IsFileAddress(path) && QFileInfo(path).suffix().isEmpty()) {
        path += QStringLiteral(".js");
    }
    const bool saved = WritePickedText(path, editor_->toPlainText().toUtf8()).ok;
    Say(saved ? DesktopWorkspace::tr("Saved %1").arg(NameWithEnding(path))
              : DesktopWorkspace::tr("Cannot write %1").arg(NameWithEnding(path)),
        !saved);
}

void ScriptWindow::OnRun() {
    output_->clear();
    Say(DesktopWorkspace::tr("The script is running..."));
    copy_ = workspace_.session_.Copy();
    const auto start = copy_->ContentId();
    dialog_.running = true;
    Update();
    const auto print = [this, output = output_](const QString& text) {
        QMetaObject::invokeMethod(output, [this, output = output_, text]() { output->appendPlainText(text); }, Qt::QueuedConnection);
    };
    thread_.reset(QThread::create([this, print, script = editor_->toPlainText()]() {
        result_ = runner_.Run(script, *copy_, print);
    }));
    QObject::connect(thread_.get(), &QThread::finished, &dialog_, [&, start]() {
        dialog_.running = false;
        Update();
        if (!result_.ok) {
            QString problem = result_.line > 0 ? DesktopWorkspace::tr("Line %1: %2").arg(result_.line).arg(result_.error) : result_.error;
            if (!problem.isEmpty() && !QStringLiteral(".!?").contains(problem.back())) {
                problem += QLatin1Char('.');
            }
            Say(result_.stopped ? DesktopWorkspace::tr("The script was stopped. The part has not changed.")
                                : problem + QLatin1Char(' ') + DesktopWorkspace::tr("The part has not changed."),
                !result_.stopped);
            if (result_.line > 0) {
                editor_->GoToLine(result_.line);
            }
            return;
        }
        if (copy_->ContentId() == start) {
            Say(DesktopWorkspace::tr("The script has finished."));
            return;
        }
        const auto taken = workspace_.session_.Adopt("Script", *copy_);
        if (!taken.ok) {
            Say(QString::fromStdString(taken.error), true);
            return;
        }
        Say(DesktopWorkspace::tr("The script has finished. Undo takes back all of its changes."));
        emit workspace_.DocumentMutated();
    });
    thread_->setStackSize(kStackSize);
    thread_->start(QThread::NormalPriority);
}

// A script works on a copy of the document in a thread of its own. When it succeeds, the document
// takes the copy over as one undo step.
void DesktopWorkspace::OnShowScripts() {
    ScriptWindow(*this).Run();
}

} // namespace spark3d::ui::desktop
