#pragma once

// The PDM tab with a real server on this computer.
#include "desktop_test_fixture.hpp"
#include "pdm_page.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/vault_server.hpp"

#include <QCheckBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSettings>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <deque>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace {

namespace pdm = spark3d::services::pdm;
using spark3d::ui::desktop::PdmPage;

class DesktopPdmTest : public DesktopWorkspaceTest {
protected:
    DesktopPdmTest() {
        workspace.resize(1400, 900);
        workspace.show();
        ForgetVault();
        const auto vaultFolder = PathIn("server vault");
        pdm::Vault::Create(vaultFolder, "Workshop", "ada", "correct horse");
        server = std::make_unique<pdm::VaultServer>(vaultFolder);
        server->Listen(0, false);
        vault = &server->Files();
        vault->AddUser({"ada", pdm::Role::Administrator}, {"ben", pdm::Role::Editor}, "battery staple");
    }
    ~DesktopPdmTest() override { ForgetVault(); } // Or Save asks about it in the tests that follow.

    static void ForgetVault() {
        QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Desktop")).remove(QStringLiteral("pdm"));
    }

    std::filesystem::path PathIn(const char* name) const { return std::filesystem::path(folder.path().toStdU16String()) / name; }
    PdmPage& Page() { return *workspace.findChild<PdmPage*>(); }
    void Settle() { ASSERT_TRUE(QTest::qWaitFor([this]() { return Page().IsIdle(); }, 20000)); }
    QToolButton* Button(const char* name) { return workspace.findChild<QToolButton*>(QString::fromLatin1(name)); }
    QTableWidget* Table(const char* name = "pdmTable") { return workspace.findChild<QTableWidget*>(QString::fromLatin1(name)); }

    /// Hands the dialog that opens next to `use`, however long it takes. Of several that wait, the one that asked first
    /// and is of its kind gets it, and one that asks while another is used comes before those. Timers of their own
    /// would give no order on Windows, where a wrong one took the file dialog and nobody answered the dialog after it.
    template <typename Dialog>
    void Next(std::function<void(Dialog&)> use, bool panel = false) {
        Awaited next{panel, [use](QWidget& open) {
            auto* dialog = qobject_cast<Dialog*>(&open);
            if (!dialog) {
                return false;
            }
            const QPointer<QDialog> shown = dialog;
            use(*dialog);
            if (HasFatalFailure() && shown && shown->isVisible()) {
                ADD_FAILURE() << "left open: " << Describe(*shown);
                shown->reject(); // Nothing else would answer it.
            }
            return true;
        }};
        const bool inside = nextAwaited <= awaited.size();
        awaited.insert(inside ? awaited.begin() + static_cast<std::ptrdiff_t>(nextAwaited) : awaited.end(), std::move(next));
        if (inside) {
            ++nextAwaited;
        }
        Poll();
    }
    /// The same for the panel of a command, which is not a dialog over the window.
    void NextPanel(std::function<void(QDialog&)> use) { Next<QDialog>(std::move(use), true); }

    /// Looks again soon. A timer that repeats would stand still while a dialog is in use.
    void Poll() {
        if (polling || awaited.empty()) {
            return;
        }
        polling = true;
        QTimer::singleShot(10, &workspace, [this]() {
            polling = false;
            AnswerAwaited();
        });
    }
    void AnswerAwaited() {
        if (awaited.empty()) {
            return;
        }
        Poll();
        const std::size_t count = awaited.size();
        for (std::size_t i = 0; i < count; ++i) {
            QWidget* open = awaited[i].panel ? OpenPanel() : QApplication::activeModalWidget();
            if (open && std::find(inUse.begin(), inUse.end(), open) == inUse.end() && Hand(i, *open)) {
                return;
            }
        }
        if (++polls > 1500) {
            const QWidget* open = QApplication::activeModalWidget();
            ADD_FAILURE() << "the awaited dialog did not open" << (open ? ", but " + Describe(*open) : std::string()) << ": " << Error();
            awaited.pop_front();
            polls = 0;
        }
    }
    /// Gives the open dialog to the one that waits at `index`, if it is of its kind.
    bool Hand(std::size_t index, QWidget& open) {
        const auto at = awaited.begin() + static_cast<std::ptrdiff_t>(index);
        const Awaited taker = *at;
        awaited.erase(at);
        const int waited = std::exchange(polls, 0);
        const std::size_t outer = std::exchange(nextAwaited, std::size_t{0});
        inUse.push_back(&open);
        const bool taken = taker.use(open);
        inUse.pop_back();
        nextAwaited = outer;
        if (!taken) {
            // Nothing was asked for meanwhile, so its place is the same.
            awaited.insert(awaited.begin() + static_cast<std::ptrdiff_t>(index), taker);
            polls = waited;
        }
        return taken;
    }
    void NextText(const QString& text) {
        Next<QInputDialog>([text](QInputDialog& dialog) {
            dialog.setTextValue(text);
            dialog.accept();
        });
    }
    static void Type(QDialog& dialog, const char* field, const QString& text) {
        auto* line = dialog.findChild<QLineEdit*>(QString::fromLatin1(field));
        ASSERT_NE(line, nullptr) << field;
        line->setText(text);
    }
    void NextCheckIn(const QString& comment, bool keep) {
        Next<QDialog>([comment, keep](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmCheckInDialog"));
            dialog.findChild<QPlainTextEdit*>()->setPlainText(comment);
            dialog.findChild<QCheckBox*>()->setChecked(keep);
            dialog.accept();
        });
    }

    void Connect(const QString& user = QStringLiteral("ada"), const QString& password = QStringLiteral("correct horse")) {
        Next<QDialog>([this, user, password](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmConnectDialog"));
            Type(dialog, "pdmServer", QStringLiteral("127.0.0.1:%1").arg(server->Port()));
            Type(dialog, "pdmUser", user);
            Type(dialog, "pdmPassword", password);
            Type(dialog, "pdmFolder", folder.filePath(QStringLiteral("copies")));
            Next<QMessageBox>([this](QMessageBox& box) {
                EXPECT_EQ(box.objectName(), QStringLiteral("pdmFingerprint"));
                EXPECT_TRUE(box.informativeText().contains(pdm::FingerprintOf(PathIn("server vault"))));
                box.button(QMessageBox::Yes)->click();
            });
            dialog.accept();
        });
        Click("pdmConnectButton");
        Settle();
    }

    void SelectFile(const QString& name) {
        Table()->clearSelection();
        const auto found = Table()->findItems(name, Qt::MatchExactly);
        ASSERT_FALSE(found.isEmpty()) << name.toStdString();
        // selectRow would look at the keys that an earlier test held down.
        Table()->selectionModel()->select(Table()->model()->index(found.front()->row(), 0),
                                          QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        Settle();
        ASSERT_EQ(Table()->selectionModel()->selectedRows().size(), 1);
    }
    std::string Text(const char* table, int row, int column) { return Table(table)->item(row, column)->text().toStdString(); }

    void NextNewFile(const QString& name, const QString& comment, bool keep) {
        Next<QDialog>([name, comment, keep](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmNewFileDialog"));
            Type(dialog, "pdmNewName", name);
            dialog.findChild<QPlainTextEdit*>()->setPlainText(comment);
            dialog.findChild<QCheckBox*>()->setChecked(keep);
            dialog.accept();
            ASSERT_FALSE(dialog.isVisible()) << Describe(dialog);
        });
    }
    /// What the Properties tab says about `property`, or nothing.
    QString Property(const QString& property) {
        const auto* table = Table("pdmProperties");
        for (int i = 0; i < table->rowCount(); ++i) {
            if (table->item(i, 0)->text() == property) {
                return table->item(i, 1)->text();
            }
        }
        return {};
    }

    /// Puts a new box into the vault, checked out or not.
    void AddPart(const QString& name, bool keep) {
        AddBox(10, 20, 30);
        NextNewFile(name, QStringLiteral("First"), keep);
        Click("pdmAddDocumentButton");
        Settle();
    }
    QString Copy(const char* path) const { return folder.filePath(QStringLiteral("copies/Workshop/") + QString::fromUtf8(path)); }
    void Edit() { AddBox(5, 5, 5, {50, 0, 0}); }

    struct Awaited {
        bool panel = false;
        std::function<bool(QWidget&)> use; // False when the open dialog is of another kind
    };

    std::unique_ptr<pdm::VaultServer> server;
    pdm::Vault* vault = nullptr;
    std::deque<Awaited> awaited;
    std::size_t nextAwaited = std::numeric_limits<std::size_t>::max(); // Where Next() puts a dialog: at the end, unless a dialog is in use
    std::vector<QWidget*> inUse;
    int polls = 0; // Of the first awaited dialog
    bool polling = false;
};

} // namespace
