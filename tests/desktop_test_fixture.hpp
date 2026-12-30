#pragma once

#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <gtest/gtest.h>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>
#include <string>
#include <string_view>

namespace {

using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Vec3;
using spark3d::ui::desktop::DesktopWorkspace;
using spark3d::viewport::SelectionInfo;
using spark3d::viewport::SelectionKind;

constexpr double kPi = std::numbers::pi;

/// Enters `path` in an open file dialog. QFileDialog::selectFile alone does nothing once the name field has the
/// keyboard, and whether it has it yet depends on how fast the computer is.
inline void NameFile(QFileDialog& dialog, const QString& path) {
    dialog.selectFile(path);
    if (auto* name = dialog.findChild<QLineEdit*>(QStringLiteral("fileNameEdit"))) {
        name->setText(QDir::toNativeSeparators(path));
    }
}

class DesktopWorkspaceTest : public ::testing::Test {
protected:
    DesktopWorkspaceTest() {
        PlaceParts(kLink);
        // Without the shell window around it, the workspace has nobody to refresh it.
        QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, &workspace,
                         [this]() { workspace.RefreshFromDocument(); });
        QObject::connect(&workspace, &DesktopWorkspace::StatusMessage, &workspace,
                         [this](const QString& message) { status = message.toStdString(); });
        QObject::connect(&workspace, &DesktopWorkspace::DocumentTitleChanged, &workspace,
                         [this](const QString& name) { title = name.toStdString(); });
        // A dialog or panel that nobody answers would block the test, and all tests after it, for ever.
        auto* watch = new QTimer(&workspace);
        QObject::connect(watch, &QTimer::timeout, &workspace, [this]() { CloseUnansweredDialog(); });
        watch->start(100);
    }

    /// What is open, for the message of a test that fails.
    static std::string Describe(const QWidget& open) {
        QString text = QStringLiteral("%1 \"%2\" with the title \"%3\"")
                           .arg(QString::fromLatin1(open.metaObject()->className()), open.objectName(), open.windowTitle());
        if (const auto* box = qobject_cast<const QMessageBox*>(&open)) {
            text += QStringLiteral(" and the text \"%1\"").arg(box->text());
        } else if (const auto* message = open.findChild<QLabel*>(QStringLiteral("panelMessage")); message && !message->text().isEmpty()) {
            text += QStringLiteral(" and the message \"%1\"").arg(message->text());
        }
        return text.toStdString();
    }

    /// Fails the test and closes the dialog or panel that has been open for longer than `dialogPatience`.
    void CloseUnansweredDialog() {
        QWidget* open = QApplication::activeModalWidget();
        if (!open) {
            open = OpenPanel();
        }
        if (open != unanswered || !open) {
            unanswered = open;
            unansweredFor.start();
            return;
        }
        // A progress window waits for the program, not for an answer, and a busy computer takes its time.
        const qint64 patience = qobject_cast<const QProgressDialog*>(open) ? 5 * dialogPatience : dialogPatience;
        if (unansweredFor.elapsed() < patience) {
            return;
        }
        unanswered = nullptr;
        ADD_FAILURE() << "nobody answered " << Describe(*open) << ", so the test closed it. " << status;
        if (auto* dialog = qobject_cast<QDialog*>(open)) {
            dialog->reject();
        } else {
            open->close();
        }
    }

    void Click(const QString& buttonName) {
        auto* button = workspace.findChild<QToolButton*>(buttonName);
        if (auto* listed = workspace.findChild<QAction*>(buttonName); listed && !button) {
            listed->trigger(); // In the list of a drop-down button
            return;
        }
        ASSERT_NE(button, nullptr) << buttonName.toStdString();
        ASSERT_TRUE(button->isEnabled()) << buttonName.toStdString();
        button->click();
    }

    /// The command panel or message box that is open now, or nothing.
    QDialog* OpenDialog() {
        if (auto* panel = OpenPanel()) {
            return panel;
        }
        return qobject_cast<QDialog*>(QApplication::activeModalWidget());
    }

    /// The command panel that is open now, or nothing.
    QDialog* OpenPanel() {
        for (auto* panel : workspace.findChildren<QDialog*>(QStringLiteral("commandPanel"))) {
            if (panel->isVisibleTo(&workspace)) {
                return panel;
            }
        }
        return nullptr;
    }

    /// Clicks a ribbon button and hands the panel it opens to `use`, which has to close it.
    void ClickAndUse(const QString& buttonName, const std::function<void(QDialog&)>& use) {
        bool sawDialog = false;
        QTimer::singleShot(0, [&]() {
            if (auto* dialog = OpenDialog()) {
                sawDialog = true;
                use(*dialog);
            }
        });
        Click(buttonName);
        EXPECT_TRUE(sawDialog) << buttonName.toStdString() << ": " << status;
    }

    /// Enters `values` into a panel and accepts it. For a drop-down list the value is the index of
    /// the entry. When the panel refuses, this keeps the reason for Error() and cancels.
    void Accept(QDialog& dialog, const std::map<QString, double>& values = {}) {
        for (const auto& [name, value] : values) {
            if (auto* number = dialog.findChild<QDoubleSpinBox*>(name)) {
                number->setValue(value);
            } else if (auto* count = dialog.findChild<QSpinBox*>(name)) {
                count->setValue(static_cast<int>(value));
            } else if (auto* check = dialog.findChild<QCheckBox*>(name)) {
                check->setChecked(value != 0.0);
            } else if (auto* choice = dialog.findChild<QComboBox*>(name)) {
                choice->setCurrentIndex(static_cast<int>(value));
            } else {
                ADD_FAILURE() << "the dialog has no input " << name.toStdString();
            }
        }
        dialog.accept();
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("panelMessage"));
        if (dialog.result() != QDialog::Accepted && message) {
            refusal = message->text().toStdString();
            dialog.reject();
        }
    }

    /// Clicks a ribbon button, enters `values` into the panel it opens and accepts it.
    void ClickAndAccept(const QString& buttonName, const std::map<QString, double>& values = {}) {
        refusal.clear();
        ClickAndUse(buttonName, [&](QDialog& dialog) { Accept(dialog, values); });
    }

    /// What Place Component does with a part from another file, as in the Application Options.
    static constexpr int kAsk = 0;
    static constexpr int kCopy = 1;
    static constexpr int kLink = 2;
    static void PlaceParts(int how) {
        QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Desktop")).setValue(QStringLiteral("options/placing"), how);
    }

    std::string AddBox(double dx, double dy, double dz, Vec3 origin = {}) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.origin = origin;
        f.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
        return result.affectedBodyIds.at(0);
    }

    /// Adds a block of 40 x 40 x 30 beside the model, called "Box1".
    std::string AddNamedBox() {
        return AddBody(FeatureType::Box, "Box1", {{"dx", 40}, {"dy", 40}, {"dz", 30}}, 0.0);
    }
    /// Adds a flat sheet beside the model, 2 mm thick and `length` long along X.
    std::string AddSheet(double width, double length) {
        return AddBody(FeatureType::SheetMetalFace, "Sheet1", {{"width", width}, {"length", length}, {"thickness", 2}}, 0.0);
    }
    /// Adds a cylinder with a radius of 18 and a height of 45 beside the model, called "Cylinder1".
    std::string AddCylinder() {
        return AddBody(FeatureType::Cylinder, "Cylinder1", {{"radius", 18}, {"height", 45}}, 18.0);
    }
    std::string AddBody(FeatureType type, const char* name, std::map<std::string, double> values, double reach) {
        FeatureNode f;
        f.type = type;
        f.name = name;
        f.parameters = std::move(values);
        for (const auto& body : session.ListBodies()) {
            f.origin.x = std::max(f.origin.x, body.bounds.max.x + 15.0 + reach);
        }
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
        return result.ok ? result.affectedBodyIds.at(0) : std::string();
    }

    std::string Face(const std::string& body, Vec3 normal) const {
        for (const auto& f : session.ListFaces(body)) {
            const Vec3& n = f.info.normal;
            if (n.x * normal.x + n.y * normal.y + n.z * normal.z > 0.999) {
                return f.id;
            }
        }
        return {};
    }

    std::string RoundFace(const std::string& body) const {
        for (const auto& f : session.ListFaces(body)) {
            if (f.info.surfaceType == FaceSurfaceType::Cylinder) {
                return f.id;
            }
        }
        return {};
    }

    /// The edge of a body whose middle lies at this place, counted from the corner of the body.
    std::string EdgeAt(const std::string& body, Vec3 middle) const {
        const Vec3 corner = session.GetBodyBoundingBox(body).value.min;
        for (const auto& e : session.ListEdges(body)) {
            const Vec3& m = e.info.midpoint;
            if (std::hypot(m.x - corner.x - middle.x, m.y - corner.y - middle.y, m.z - corner.z - middle.z) < 1.0e-3) {
                return e.id;
            }
        }
        return {};
    }

    /// Selects a body, face or edge the way a click in the 3D view does. `add` is a click with Ctrl.
    void Select(const std::string& id, bool add = false) {
        const auto pick = [&](SelectionKind kind, const std::string& body, int index) {
            SelectionInfo item;
            item.kind = kind;
            item.bodyId = body;
            item.subId = kind == SelectionKind::Body ? std::string() : id;
            item.occtIndex = index;
            item.label = id;
            workspace.Select(item, add);
        };
        for (const auto& body : session.ListBodies()) {
            if (body.id == id) {
                return pick(SelectionKind::Body, id, -1);
            }
            for (const auto& face : session.ListFaces(body.id)) {
                if (face.id == id) {
                    return pick(SelectionKind::Face, body.id, face.currentIndex);
                }
            }
            for (const auto& edge : session.ListEdges(body.id)) {
                if (edge.id == id) {
                    return pick(SelectionKind::Edge, body.id, edge.currentIndex);
                }
            }
        }
        FAIL() << "there is no " << id;
    }

    /// What the browser and the messages call a body, such as "Solid1".
    std::string NameOf(const std::string& body) const {
        return spark3d::document::BodyName(spark3d::document::ReadBrowserNotes(session), body);
    }

    /// The row with this text in the model browser.
    QTreeWidgetItem* Row(const std::string& text) {
        const auto rows = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"))
                              ->findItems(QString::fromStdString(text), Qt::MatchExactly | Qt::MatchRecursive);
        return rows.isEmpty() ? nullptr : rows.front();
    }

    /// Clicks an export button, picks `name` in a temporary folder and returns the file's content.
    QByteArray Export(const QString& buttonName, const QString& name) {
        const QString path = folder.filePath(name);
        QTimer::singleShot(0, [&]() {
            auto* save = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(save, nullptr) << status;
            NameFile(*save, path);
            static_cast<QDialog*>(save)->accept();
        });
        Click(buttonName);
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << status;
        return file.readAll();
    }

    /// Picks `path` in the file dialog that opens next.
    void PickFile(const QString& path) {
        QTimer::singleShot(0, [this, path]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr) << status;
            NameFile(*dialog, path);
            static_cast<QDialog*>(dialog)->accept();
        });
    }

    /// Adds the parts of a file to the document on show.
    void ImportHere(const QString& path) {
        PickFile(path);
        workspace.ExecuteRegistryCommand(QStringLiteral("file.import_here"));
    }

    /// Presses a button in the message box that opens next, then runs `next`.
    void Answer(QMessageBox::StandardButton button, const std::function<void()>& next = {}, int tries = 200) {
        // Ends with the test, so that it never waits for a box of the next one.
        QTimer::singleShot(tries == 200 ? 0 : 10, &workspace, [this, button, next, tries]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box && tries > 0) {
                Answer(button, next, tries - 1); // Showing a box over a visible window takes a moment.
                return;
            }
            ASSERT_NE(box, nullptr);
            if (next) {
                next();
            }
            box->button(button)->click();
        });
    }

    /// A new part starts with the unit that is offered.
    void Run(const char* command) {
        if (std::string_view(command) == "file.new") {
            QTimer::singleShot(0, &workspace, [this]() {
                if (auto* ask = workspace.findChild<QDialog*>(QStringLiteral("newDocumentDialog"))) {
                    ask->accept();
                }
            });
        }
        workspace.ExecuteRegistryCommand(QString::fromLatin1(command));
    }

    double Volume(const std::string& body) const { return session.GetBodyVolume(body).value; }
    std::string LastBody() const { return session.ListBodies().back().id; }
    std::string Error() const {
        return refusal.empty() ? workspace.findChild<QLabel*>(QStringLiteral("errorLabel"))->text().toStdString() : refusal;
    }

    /// The last command must have added exactly one feature of this type.
    void ExpectAdded(FeatureType type, std::size_t total) {
        const auto features = session.ListFeatures();
        ASSERT_EQ(features.size(), total) << Error();
        EXPECT_EQ(features.back().type, type);
        EXPECT_TRUE(Error().empty()) << Error();
        EXPECT_TRUE(session.ValidateAll());
        for (const auto& [name, value] : features.back().parameters) {
            EXPECT_TRUE(spark3d::document::IsKnownParameter(type, name)) << name;
        }
    }

    DocumentSession session;
    DesktopWorkspace workspace{session};
    std::string status;
    std::string title;
    std::string refusal; // Why the last panel did not accept its values
    QTemporaryDir folder;
    const Vec3 up{0, 0, 1};
    qint64 dialogPatience = 120000; // In milliseconds. No test leaves a dialog open for so long.
    QPointer<QWidget> unanswered;
    QElapsedTimer unansweredFor;
};

} // namespace
