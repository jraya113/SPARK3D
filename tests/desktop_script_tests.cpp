// The window with the scripts.
#include "desktop_test_fixture.hpp"
#include "settings.hpp"

#include <QAction>
#include <QMenu>
#include <QPlainTextEdit>


namespace {

class DesktopScriptTest : public DesktopWorkspaceTest {
protected:
    DesktopScriptTest() { spark3d::ui::desktop::Settings().remove(QStringLiteral("script")); }
    ~DesktopScriptTest() override { spark3d::ui::desktop::Settings().remove(QStringLiteral("script")); }

    void Use(const std::function<void(QDialog&, QPlainTextEdit&)>& act) {
        bool done = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            act(*dialog, *dialog->findChild<QPlainTextEdit*>(QStringLiteral("scriptText")));
            Button(*dialog, "closeScripts").click();
            done = true;
        });
        Click(QStringLiteral("scriptsButton"));
        EXPECT_TRUE(done);
    }
    static QPushButton& Button(QDialog& dialog, const char* name) { return *dialog.findChild<QPushButton*>(QString::fromLatin1(name)); }
    static void Run(QDialog& dialog) {
        Button(dialog, "runScript").click();
        EXPECT_FALSE(Button(dialog, "closeScripts").isEnabled());
        EXPECT_TRUE(QTest::qWaitFor([&]() { return Button(dialog, "runScript").isEnabled(); }, 60000));
    }
    static std::string Message(QDialog& dialog) { return dialog.findChild<QLabel*>(QStringLiteral("scriptMessage"))->text().toStdString(); }
    static QString Output(QDialog& dialog) { return dialog.findChild<QPlainTextEdit*>(QStringLiteral("scriptOutput"))->toPlainText(); }
};

} // namespace

TEST_F(DesktopScriptTest, AScriptIsOneUndoStep) {
    Use([&](QDialog& dialog, QPlainTextEdit& text) {
        text.setPlainText(QStringLiteral("for (let i = 0; i < 3; ++i) model.box(10, 10, 10, { origin: [20 * i, 0, 0] });\nprint(model.bodies().length);"));
        Run(dialog);
        EXPECT_EQ(Output(dialog), QStringLiteral("3")) << Message(dialog);
    });
    EXPECT_EQ(session.ListBodies().size(), 3u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(session.CanUndo());
    Use([](QDialog&, QPlainTextEdit& text) { EXPECT_TRUE(text.toPlainText().startsWith(QStringLiteral("for"))) << "it is kept"; });
}

TEST_F(DesktopScriptTest, AFailedOrStoppedScriptChangesNothing) {
    Use([&](QDialog& dialog, QPlainTextEdit& text) {
        text.setPlainText(QStringLiteral("model.box(10, 10, 10);\nmodel.box(-1, 1, 1);"));
        Run(dialog);
        EXPECT_NE(Message(dialog).find("Line 2"), std::string::npos) << Message(dialog);
        EXPECT_EQ(text.textCursor().blockNumber(), 1);
        EXPECT_NE(Message(dialog).find(". The part has not changed."), std::string::npos) << Message(dialog);
        text.setPlainText(QStringLiteral("model.box(10, 10, 10); while (true) { }"));
        QTimer::singleShot(300, &dialog, [&]() { Button(dialog, "stopScript").click(); });
        Run(dialog);
        EXPECT_NE(Message(dialog).find("stopped"), std::string::npos) << Message(dialog);
    });
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(session.CanUndo());
}

TEST_F(DesktopScriptTest, TheExamplesWork) {
    Use([&](QDialog& dialog, QPlainTextEdit& text) {
        int tried = 0;
        for (auto* action : Button(dialog, "newScript").menu()->actions()) {
            if (!action->text().startsWith(QStringLiteral("Example"))) {
                continue;
            }
            action->trigger();
            EXPECT_FALSE(text.toPlainText().isEmpty());
            Run(dialog);
            EXPECT_NE(Message(dialog).find("has finished"), std::string::npos) << action->text().toStdString() << ": " << Message(dialog);
            ++tried;
        }
        EXPECT_EQ(tried, 3);
        dialog.findChild<QAction*>(QStringLiteral("scriptFromPart"))->trigger();
        EXPECT_TRUE(text.toPlainText().contains(QStringLiteral("model.add"))) << Message(dialog);
    });
    ASSERT_EQ(session.ListBodies().size(), 2u);
    const auto gear = session.ListBodies()[1];
    EXPECT_NEAR(gear.bounds.SizeX(), 44.0, 0.1);
    EXPECT_NEAR(gear.volume, std::numbers::pi * (400.0 - 16.0) * 10.0, 700.0) << "near a disc with the pitch diameter";
}
