#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "code_editor.hpp"
#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "settings.hpp"
#include "theme.hpp"

#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/services/scripting/script_runner.hpp"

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
#include <QSaveFile>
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

// A script works on a copy of the document in a thread of its own. When it succeeds, the document
// takes the copy over as one undo step.
void DesktopWorkspace::OnShowScripts() {
    ScriptDialog dialog(this);
    dialog.setWindowTitle(tr("Scripts"));
    dialog.setObjectName(QStringLiteral("scriptDialog"));
    dialog.resize(900, 640);
    auto* layout = new QVBoxLayout(&dialog);

    auto* parts = new QSplitter(Qt::Vertical, &dialog);
    auto* editor = new CodeEditor(ScriptRunner::Keywords(), ScriptRunner::ModelFunctions(), parts);
    editor->setObjectName(QStringLiteral("scriptText"));
    editor->setPlaceholderText(tr("model.box(60, 40, 5);"));
    editor->setPlainText(Settings().value(kLastScript).toString());
    auto* output = new QPlainTextEdit(parts);
    output->setObjectName(QStringLiteral("scriptOutput"));
    output->setReadOnly(true);
    output->setMaximumBlockCount(kMostOutputLines);
    output->setPlaceholderText(tr("What the script prints appears here."));
    parts->setStretchFactor(0, 4);
    parts->setStretchFactor(1, 1);
    layout->addWidget(parts, 1);

    auto* message = new QLabel(&dialog);
    message->setObjectName(QStringLiteral("scriptMessage"));
    message->setWordWrap(true);
    layout->addWidget(message);
    const auto say = [&](const QString& text, bool isProblem = false) {
        message->setStyleSheet(isProblem ? QStringLiteral("color: %1;").arg(CurrentTheme().error.name()) : QString());
        message->setText(text);
    };

    auto* buttons = new QHBoxLayout;
    const auto addButton = [&](const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        buttons->addWidget(button);
        return button;
    };
    auto* create = addButton("newScript", tr("New"));
    auto* open = addButton("openScript", tr("Open..."));
    auto* save = addButton("saveScript", tr("Save As..."));
    buttons->addStretch();
    auto* run = addButton("runScript", tr("Run"));
    auto* stop = addButton("stopScript", tr("Stop"));
    auto* close = addButton("closeScripts", tr("Close"));
    layout->addLayout(buttons);

    auto* menu = new QMenu(create);
    const auto addExample = [&](const QString& label, const QString& text) {
        // As an edit, so that undo brings the earlier text back.
        menu->addAction(label, &dialog, [editor, text]() {
            editor->selectAll();
            editor->insertPlainText(text);
            editor->GoToLine(1);
        });
    };
    addExample(tr("Empty Script"), QString());
    addExample(tr("Example: Plate with Holes"), QString::fromUtf8(kPlateExample));
    addExample(tr("Example: Gear"), QString::fromUtf8(kGearExample));
    addExample(tr("Example: List the Part"), QString::fromUtf8(kListExample));
    menu->addSeparator();
    auto* fromPart = menu->addAction(tr("From This Part"));
    fromPart->setObjectName(QStringLiteral("scriptFromPart"));
    create->setMenu(menu);

    ScriptRunner runner;
    const auto update = [&]() {
        for (QWidget* part : {static_cast<QWidget*>(create), static_cast<QWidget*>(open), static_cast<QWidget*>(save), static_cast<QWidget*>(close)}) {
            part->setEnabled(!dialog.running);
        }
        editor->setReadOnly(dialog.running);
        run->setEnabled(!dialog.running && !editor->toPlainText().trimmed().isEmpty());
        stop->setEnabled(dialog.running);
    };
    connect(editor, &QPlainTextEdit::textChanged, &dialog, update);
    connect(fromPart, &QAction::triggered, &dialog, [&]() {
        const auto script = services::automation::ModelApi(session_).WriteScript();
        if (!script) {
            say(QString::fromStdString(script.error), true);
            return;
        }
        editor->selectAll();
        editor->insertPlainText(QString::fromStdString(script.value));
        editor->GoToLine(1);
    });
    const QString filter = tr("Scripts (*.js)");
    connect(open, &QPushButton::clicked, &dialog, [&]() {
        const QString path = files::OpenFileName(&dialog, tr("Open Script"), {}, filter);
        if (path.isEmpty()) {
            return;
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > kLargestScript) {
            say(tr("Cannot open %1").arg(QFileInfo(path).fileName()), true);
            return;
        }
        editor->setPlainText(QString::fromUtf8(file.readAll()));
        say(QFileInfo(path).fileName());
    });
    connect(save, &QPushButton::clicked, &dialog, [&]() {
        QString path = files::SaveFileName(&dialog, tr("Save Script"), kCoreCanOpenPickedFiles ? QString() : tr("Script") + QStringLiteral(".js"), filter);
        if (path.isEmpty()) {
            return;
        }
        if (!IsFileAddress(path) && QFileInfo(path).suffix().isEmpty()) {
            path += QStringLiteral(".js");
        }
        QSaveFile file(path);
        // A tablet lets the app write to the picked file only, not beside it.
        file.setDirectWriteFallback(!kCoreCanOpenPickedFiles);
        const QByteArray text = editor->toPlainText().toUtf8();
        const bool saved = file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.commit();
        say(saved ? tr("Saved %1").arg(QFileInfo(path).fileName()) : tr("Cannot write %1").arg(QFileInfo(path).fileName()), !saved);
    });

    std::unique_ptr<document::ICommandSession> copy;
    std::unique_ptr<QThread> thread;
    ScriptResult result;
    connect(run, &QPushButton::clicked, &dialog, [&]() {
        output->clear();
        say(tr("The script is running..."));
        copy = session_.Copy();
        const auto start = copy->ContentId();
        dialog.running = true;
        update();
        const auto print = [output](const QString& text) {
            QMetaObject::invokeMethod(output, [output, text]() { output->appendPlainText(text); }, Qt::QueuedConnection);
        };
        thread.reset(QThread::create([&runner, &result, &copy, print, script = editor->toPlainText()]() {
            result = runner.Run(script, *copy, print);
        }));
        connect(thread.get(), &QThread::finished, &dialog, [&, start]() {
            dialog.running = false;
            update();
            if (!result.ok) {
                say(result.stopped ? tr("The script was stopped. The part has not changed.")
                                   : (result.line > 0 ? tr("Line %1: %2").arg(result.line).arg(result.error) : result.error) +
                                         QLatin1Char(' ') + tr("The part has not changed."),
                    !result.stopped);
                if (result.line > 0) {
                    editor->GoToLine(result.line);
                }
                return;
            }
            if (copy->ContentId() == start) {
                say(tr("The script has finished."));
                return;
            }
            const auto taken = session_.Adopt("Script", *copy);
            if (!taken.ok) {
                say(QString::fromStdString(taken.error), true);
                return;
            }
            say(tr("The script has finished. Undo takes back all of its changes."));
            emit DocumentMutated();
        });
        thread->setStackSize(kStackSize);
        thread->start(QThread::NormalPriority);
    });
    connect(stop, &QPushButton::clicked, &dialog, [&]() { runner.Stop(); });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::close);

    update();
    dialog.exec();
    if (thread) {
        thread->wait();
    }
    Settings().setValue(kLastScript, editor->toPlainText());
}

} // namespace spark3d::ui::desktop
