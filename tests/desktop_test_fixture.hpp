#pragma once

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <gtest/gtest.h>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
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

namespace {

using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Vec3;
using spark3d::ui::desktop::DesktopWorkspace;

constexpr double kPi = std::numbers::pi;

class DesktopWorkspaceTest : public ::testing::Test {
protected:
    DesktopWorkspaceTest() {
        // Without the shell window around it, the workspace has nobody to refresh it.
        QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, &workspace,
                         [this]() { workspace.RefreshFromDocument(); });
        QObject::connect(&workspace, &DesktopWorkspace::StatusMessage, &workspace,
                         [this](const QString& message) { status = message.toStdString(); });
        QObject::connect(&workspace, &DesktopWorkspace::DocumentTitleChanged, &workspace,
                         [this](const QString& name) { title = name.toStdString(); });
    }

    void Click(const QString& buttonName) {
        auto* button = workspace.findChild<QToolButton*>(buttonName);
        ASSERT_NE(button, nullptr) << buttonName.toStdString();
        ASSERT_TRUE(button->isEnabled()) << buttonName.toStdString();
        button->click();
    }

    /// Clicks a ribbon button, enters `values` into the dialog it opens and accepts it.
    /// For a drop-down list the value is the index of the entry.
    void ClickAndAccept(const QString& buttonName, const std::map<QString, double>& values = {}) {
        bool sawDialog = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) {
                return;
            }
            sawDialog = true;
            for (const auto& [name, value] : values) {
                if (auto* number = dialog->findChild<QDoubleSpinBox*>(name)) {
                    number->setValue(value);
                } else if (auto* count = dialog->findChild<QSpinBox*>(name)) {
                    count->setValue(static_cast<int>(value));
                } else if (auto* choice = dialog->findChild<QComboBox*>(name)) {
                    choice->setCurrentIndex(static_cast<int>(value));
                } else {
                    ADD_FAILURE() << "the dialog has no input " << name.toStdString();
                }
            }
            dialog->accept();
        });
        Click(buttonName);
        EXPECT_TRUE(sawDialog) << buttonName.toStdString() << ": " << status;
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

    /// Selects a body, face or edge the way a user does in the model browser.
    void Select(const std::string& id) {
        auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
        ASSERT_NE(browser, nullptr);
        const auto items =
            browser->findItems(QString::fromStdString(id), Qt::MatchExactly | Qt::MatchRecursive);
        ASSERT_FALSE(items.isEmpty()) << id;
        emit browser->itemClicked(items.front(), 0);
    }

    /// Clicks an export button, picks `name` in a temporary folder and returns the file's content.
    QByteArray Export(const QString& buttonName, const QString& name) {
        const QString path = folder.filePath(name);
        QTimer::singleShot(0, [&]() {
            auto* save = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(save, nullptr) << status;
            save->selectFile(path);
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
            dialog->selectFile(path);
            static_cast<QDialog*>(dialog)->accept();
        });
    }

    /// Presses a button in the message box that opens next, then runs `next`.
    void Answer(QMessageBox::StandardButton button, const std::function<void()>& next = {}) {
        QTimer::singleShot(0, [button, next]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            ASSERT_NE(box, nullptr);
            if (next) {
                next();
            }
            box->button(button)->click();
        });
    }

    void Run(const char* command) { workspace.ExecuteRegistryCommand(QString::fromLatin1(command)); }

    double Volume(const std::string& body) const { return session.GetBodyVolume(body).value; }
    std::string LastBody() const { return session.ListBodies().back().id; }
    std::string Error() const {
        return workspace.findChild<QLabel*>(QStringLiteral("errorLabel"))->text().toStdString();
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
    QTemporaryDir folder;
    const Vec3 up{0, 0, 1};
};

} // namespace
