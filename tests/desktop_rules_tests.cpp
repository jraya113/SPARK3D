// The window with the design rules.
#include "desktop_test_fixture.hpp"

#include "spark3d/document/design_rules.hpp"

#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSignalSpy>

namespace {

class DesktopRulesTest : public DesktopWorkspaceTest {
protected:
    DesktopRulesTest() {
        EXPECT_TRUE(session.SetGlobalParameter("width", "40").ok);
        EXPECT_TRUE(session.SetGlobalParameter("depth", "10").ok);
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Block1";
        f.parameters = {{"dx", 40.0}, {"dy", 10.0}, {"dz", 10.0}};
        f.formulas = {{"dx", "width"}, {"dy", "depth"}};
        body = session.AddFeature(f).affectedBodyIds.at(0);
        workspace.RefreshFromDocument();
    }

    /// Opens the window and lets `act` use it. `answer` is for the question about unsaved rules.
    void Use(const std::function<void(QDialog&, QPlainTextEdit&)>& act, QMessageBox::StandardButton answer = QMessageBox::NoButton) {
        bool done = false;
        bool asked = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            act(*dialog, *dialog->findChild<QPlainTextEdit*>(QStringLiteral("ruleText")));
            if (answer != QMessageBox::NoButton) {
                QTimer::singleShot(0, [&]() {
                    auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    ASSERT_NE(question, nullptr);
                    asked = true;
                    question->button(answer)->click();
                });
            }
            Press(*dialog, "closeRules");
            done = true;
        });
        Click(QStringLiteral("rulesButton"));
        EXPECT_TRUE(done);
        EXPECT_EQ(asked, answer != QMessageBox::NoButton);
    }

    static void Press(QDialog& dialog, const char* name) { dialog.findChild<QPushButton*>(QString::fromLatin1(name))->click(); }
    static std::string Message(QDialog& dialog) {
        return dialog.findChild<QLabel*>(QStringLiteral("ruleMessage"))->text().toStdString();
    }

    std::string body;
};

} // namespace

TEST_F(DesktopRulesTest, ARuleIsWrittenCheckedAndUsed) {
    Use([&](QDialog& dialog, QPlainTextEdit& text) {
        EXPECT_FALSE(text.isEnabled()) << "no rule yet";
        Press(dialog, "addRule");
        text.setPlainText(QStringLiteral("note('Deep');\ndepth := widht / 2;"));
        Press(dialog, "applyRules");
        EXPECT_NE(Message(dialog).find("line 2"), std::string::npos) << Message(dialog);
        EXPECT_EQ(text.textCursor().blockNumber(), 1) << "the cursor is in the wrong line";
        EXPECT_TRUE(session.Rules().empty());
        text.setPlainText(QStringLiteral("depth := width / 2;\nnote('Depth ', depth);"));
        Press(dialog, "applyRules");
        EXPECT_NE(Message(dialog).find("Depth 20"), std::string::npos) << Message(dialog);
        EXPECT_NEAR(Volume(body), 8000.0, 1e-6);
    });
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.Rules().empty());
    EXPECT_NEAR(Volume(body), 4000.0, 1e-6);
}

TEST_F(DesktopRulesTest, ClosingAsksAboutChangedRules) {
    const auto write = [](QDialog& dialog, QPlainTextEdit& text) {
        Press(dialog, "addRule");
        text.setPlainText(QStringLiteral("depth := 30;"));
    };
    Use(write, QMessageBox::Discard);
    EXPECT_TRUE(session.Rules().empty());
    Use(write, QMessageBox::Yes);
    ASSERT_EQ(session.Rules().size(), 1u);
    EXPECT_NEAR(Volume(body), 12000.0, 1e-6);
}

TEST_F(DesktopRulesTest, ARuleCanBeRenamedSwitchedOffAndDeleted) {
    ASSERT_TRUE(session.SetRules({{"First", "depth := 20;", true}, {"Second", "width := 50;", true}}).ok);
    Use([&](QDialog& dialog, QPlainTextEdit& text) {
        auto* list = dialog.findChild<QListWidget*>(QStringLiteral("ruleList"));
        ASSERT_EQ(list->count(), 2);
        list->setCurrentRow(1);
        EXPECT_EQ(text.toPlainText(), QStringLiteral("width := 50;"));
        list->item(0)->setText(QStringLiteral("Depth"));
        list->item(0)->setCheckState(Qt::Unchecked);
        Press(dialog, "deleteRule");
        Press(dialog, "applyRules");
    });
    ASSERT_EQ(session.Rules().size(), 1u);
    EXPECT_EQ(session.Rules()[0].name, "Depth");
    EXPECT_FALSE(session.Rules()[0].enabled);
}

TEST_F(DesktopRulesTest, InsertWritesNamesOfTheDocument) {
    Use([&](QDialog& dialog, QPlainTextEdit& text) {
        Press(dialog, "addRule");
        auto* menu = dialog.findChild<QPushButton*>(QStringLiteral("insertInRule"))->menu();
        emit menu->aboutToShow();
        ASSERT_GE(menu->actions().size(), 2);
        const auto features = menu->actions().at(1)->menu()->actions();
        ASSERT_EQ(features.size(), 1);
        features.front()->trigger();
        EXPECT_EQ(text.toPlainText(), QStringLiteral("include('Block1', depth > 0);\n"));
        Press(dialog, "applyRules");
        EXPECT_EQ(session.Rules().size(), 1u) << Message(dialog);
    });
}

TEST_F(DesktopRulesTest, NotesAndRefusalsReachTheUser) {
    ASSERT_TRUE(session.SetRules({{"Limit", "if (width > 100) refuse('Too wide'); note('Width ', width);", true}}).ok);
    EXPECT_FALSE(session.SetGlobalParameter("width", "200").ok);
    const auto result = session.SetGlobalParameter("width", "60");
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.notes.size(), 1u);
    EXPECT_EQ(result.notes[0], "Width 60");
}
