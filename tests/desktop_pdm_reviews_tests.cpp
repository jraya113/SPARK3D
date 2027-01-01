// Comments, the list of what waits for the user, and the rules for reviews in the Spark Vault tab.
#include "desktop_pdm_fixture.hpp"
#include "pdm_marks.hpp"

#include <QComboBox>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QTimer>

namespace {

using spark3d::ui::desktop::MarksFrom;
using spark3d::ui::desktop::PdmMarkedPicture;
using spark3d::ui::desktop::PdmMarks;

TEST(PdmMarksTest, AreTextForTheVault) {
    PdmMarks marks{2, {QPolygonF() << QPointF(0.25, 0.5) << QPointF(0.75, 1.0), QPolygonF() << QPointF(0.1, 0.1)}};
    const auto read = MarksFrom(ToText(marks));
    EXPECT_EQ(read.page, 2);
    EXPECT_EQ(read.lines, marks.lines);
    EXPECT_EQ(ToText(PdmMarks{2, {}}), "");
    EXPECT_TRUE(MarksFrom("").lines.empty());
    EXPECT_TRUE(MarksFrom(R"({"lines":5})").lines.empty());
    const auto odd = MarksFrom(R"({"page":-4,"lines":[[0.5,"a"],[7,-7,0.5],[],{"a":1}]})");
    EXPECT_EQ(odd.page, 0);
    ASSERT_EQ(odd.lines.size(), 1U);
    EXPECT_EQ(odd.lines[0], QPolygonF() << QPointF(1.0, 0.0));
}

class DesktopPdmReviewsTest : public DesktopPdmTest {
protected:
    static void Shoot(QDialog& dialog, const char* name) {
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".png"));
        }
    }
    pdm::Id AddPart() {
        Run("file.new");
        AddBox(40, 20, 10);
        NextNewFile(QStringLiteral("part.SPARK"), QStringLiteral("First"), false);
        Click("pdmAddDocumentButton");
        Settle();
        return vault->FilesAt({"part.SPARK"}).at(0).id;
    }
    static QPushButton* ButtonIn(QDialog& dialog, const char* name) { return dialog.findChild<QPushButton*>(QString::fromLatin1(name)); }
    const pdm::Vault::User ben{"ben", pdm::Role::Approver};
};

TEST_F(DesktopPdmReviewsTest, CommentsWithADrawing) {
    Connect();
    const auto part = AddPart();
    vault->AddNote(ben, part, 1, "Rounder edges, please", R"({"page":2,"lines":[[0.2,0.2,0.4,0.4]]})");
    Click("pdmRefreshButton");
    Settle();
    SelectFile(QStringLiteral("part.SPARK"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmCommentsDialog"));
        auto* picture = dialog.findChild<PdmMarkedPicture*>();
        auto* notes = dialog.findChild<QTableWidget*>(QStringLiteral("pdmComments"));
        auto* page = dialog.findChild<QComboBox*>(QStringLiteral("pdmCommentsPage"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return picture->HasPicture() && notes->rowCount() == 1; }, 30000));
        EXPECT_EQ(page->currentIndex(), 0);
        notes->selectRow(0);
        ASSERT_TRUE(QTest::qWaitFor([&]() { return picture->HasPicture(); }, 30000));
        EXPECT_EQ(page->currentIndex(), 2) << "the direction that Ben drew on";
        EXPECT_EQ(picture->Marks().lines.size(), 1U);
        Shoot(dialog, "pdm-comments");
        ButtonIn(dialog, "pdmCommentsDone")->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return ButtonIn(dialog, "pdmCommentsOpen")->isEnabled(); }, 20000));

        ButtonIn(dialog, "pdmCommentsDraw")->click();
        EXPECT_TRUE(picture->Marks().lines.empty()) << "a drawing of the user's own";
        const QPoint middle = picture->rect().center();
        QTest::mousePress(picture, Qt::LeftButton, {}, middle);
        QTest::mouseMove(picture, middle + QPoint(30, 10));
        QTest::mouseRelease(picture, Qt::LeftButton, {}, middle + QPoint(40, 20));
        ASSERT_EQ(picture->Marks().lines.size(), 1U);
        EXPECT_NEAR(picture->Marks().lines[0].front().x(), 0.5, 0.02);
        dialog.findChild<QPlainTextEdit*>(QStringLiteral("pdmCommentsText"))->setPlainText(QStringLiteral("Like this?"));
        ButtonIn(dialog, "pdmCommentsAdd")->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return notes->rowCount() == 2; }, 20000));
        dialog.reject();
    });
    Click("pdmCommentsButton");
    Settle();
    const auto notes = vault->Notes({part});
    ASSERT_EQ(notes.size(), 2U);
    EXPECT_EQ(notes[0].doneBy, "ada");
    EXPECT_EQ(notes[1].text, "Like this?");
    EXPECT_EQ(MarksFrom(notes[1].marks).page, 2);
    EXPECT_EQ(MarksFrom(notes[1].marks).lines.size(), 1U);
}

TEST_F(DesktopPdmReviewsTest, ACommentThatWasNotAddedIsNotLostUnasked) {
    Connect();
    const auto part = AddPart();
    Click("pdmRefreshButton");
    Settle();
    SelectFile(QStringLiteral("part.SPARK"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmCommentsDialog"));
        const auto closeAnd = [&dialog](QMessageBox::StandardButton answer) {
            bool isAsked = false;
            QTimer::singleShot(0, &dialog, [&isAsked, answer]() {
                if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                    isAsked = true;
                    box->button(answer)->click();
                }
            });
            dialog.reject();
            return isAsked;
        };
        auto* text = dialog.findChild<QPlainTextEdit*>(QStringLiteral("pdmCommentsText"));
        text->setPlainText(QStringLiteral("Like this?"));
        EXPECT_TRUE(closeAnd(QMessageBox::Cancel));
        EXPECT_TRUE(dialog.isVisible());
        EXPECT_EQ(text->toPlainText(), QStringLiteral("Like this?"));
        text->clear();
        dialog.findChild<PdmMarkedPicture*>()->SetMarks({0, {{{0.2, 0.2}, {0.4, 0.4}}}});
        EXPECT_TRUE(closeAnd(QMessageBox::Discard)) << "a drawing counts too";
        EXPECT_FALSE(dialog.isVisible());
    });
    Click("pdmCommentsButton");
    Settle();
    EXPECT_TRUE(vault->Notes({part}).empty());
}

TEST_F(DesktopPdmReviewsTest, SaysWhatWaits) {
    Connect();
    const auto part = AddPart();
    auto* waiting = Button("pdmWaitingCount");
    EXPECT_FALSE(waiting->isVisible());
    QStringList told;
    QObject::connect(&Page(), &PdmPage::Message, &workspace, [&](const QString& text) { told << text; });
    vault->AddNote(ben, part, 1, "Too thin", {});
    const auto order = vault->AddOrder(ben, "Stronger", {});
    vault->AddToOrder(ben, order, {part}, pdm::OrderAction::Release);
    vault->MoveOrder(ben, order, pdm::OrderState::InReview, "Look");
    Click("pdmRefreshButton");
    Settle();
    EXPECT_TRUE(waiting->isVisible());
    EXPECT_TRUE(waiting->text().endsWith(QStringLiteral("2"))) << waiting->text().toStdString();
    EXPECT_TRUE(told.join(QLatin1Char('\n')).contains(QStringLiteral("New for you"))) << told.join(QLatin1Char('\n')).toStdString();

    const auto take = [this](const QString& what) {
        Next<QDialog>([what](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmTasksDialog"));
            auto* tasks = dialog.findChild<QTableWidget*>(QStringLiteral("pdmTasks"));
            ASSERT_TRUE(QTest::qWaitFor([&]() { return tasks->rowCount() == 2; }, 20000));
            Shoot(dialog, "pdm-tasks");
            const auto found = tasks->findItems(what, Qt::MatchContains);
            ASSERT_EQ(found.size(), 1);
            tasks->selectRow(found.front()->row());
            ButtonIn(dialog, "pdmTasksShow")->click();
        });
    };
    take(QStringLiteral("Approve"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmOrdersDialog"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return ButtonIn(dialog, "pdmOrderApprove")->isEnabled(); }, 20000));
        dialog.reject();
    });
    waiting->click();
    Settle();
    take(QStringLiteral("Answer"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmCommentsDialog"));
        dialog.reject();
    });
    Click("pdmWaitingButton");
    Settle();
    EXPECT_EQ(Table()->selectedItems().isEmpty(), false) << "the file is selected";
}

TEST_F(DesktopPdmReviewsTest, TheVaultWantsASecondPerson) {
    Connect();
    AddPart();
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmVaultSettingsDialog"));
        dialog.findChild<QCheckBox*>(QStringLiteral("pdmSecondPerson"))->setChecked(true);
        Shoot(dialog, "pdm-review-rules");
        dialog.accept();
    });
    Click("pdmVaultSettingsButton");
    Settle();
    EXPECT_TRUE(vault->Settings().reviews.secondPerson);
    EXPECT_FALSE(vault->Settings().reviews.notesDone);
}

} // namespace
