#include "choice_search.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QTest>
#include <QVBoxLayout>

#include <algorithm>

namespace {

class ChoiceSearchTest : public ::testing::Test {
protected:
    ChoiceSearchTest() {
        window.resize(300, 200);
        auto* layout = new QVBoxLayout(&window);
        choice = new QComboBox(&window);
        choice->setObjectName(QStringLiteral("material"));
        choice->addItems({QStringLiteral("Generic"), QStringLiteral("Steel"), QStringLiteral("Aluminum"), QStringLiteral("Stainless Steel")});
        layout->addWidget(choice);
        layout->addStretch();
        spark3d::ui::desktop::SearchWhileTyping(*choice, true);
        window.show();
        choice->lineEdit()->setFocus();
        choice->lineEdit()->selectAll();
    }

    /// As Android's keyboard hands over a text
    void Type(const char* text) {
        QInputMethodEvent event;
        event.setCommitString(QString::fromLatin1(text));
        QApplication::sendEvent(choice->lineEdit(), &event);
    }

    QListWidget* List() { return window.findChild<QListWidget*>(QStringLiteral("materialFound")); }
    static int OpenWindows() {
        const auto all = QApplication::topLevelWidgets();
        return static_cast<int>(std::count_if(all.begin(), all.end(), [](const QWidget* each) { return each->isVisible(); }));
    }

    QDialog window;
    QComboBox* choice = nullptr;
};

TEST_F(ChoiceSearchTest, TheListIsPartOfTheWindow) {
    const int before = OpenWindows();
    Type("ste");
    ASSERT_NE(List(), nullptr);
    EXPECT_TRUE(List()->isVisible());
    EXPECT_EQ(OpenWindows(), before) << "Android ends the program when a window opens now";
    EXPECT_EQ(choice->completer(), nullptr);
    ASSERT_EQ(List()->count(), 2);
    EXPECT_TRUE(window.rect().contains(List()->geometry()));

    int activated = -1;
    QObject::connect(choice, &QComboBox::activated, choice, [&](int index) { activated = index; });
    QTest::mouseClick(List()->viewport(), Qt::LeftButton, {}, List()->visualItemRect(List()->item(1)).center());
    EXPECT_EQ(activated, 3);
    EXPECT_EQ(choice->currentIndex(), 3);
    EXPECT_EQ(choice->currentText(), QStringLiteral("Stainless Steel"));
    EXPECT_FALSE(List()->isVisible());
}

TEST_F(ChoiceSearchTest, ItFollowsTheTextAndTheKeys) {
    Type("ste");
    QTest::keyClick(choice->lineEdit(), Qt::Key_Down);
    QTest::keyClick(choice->lineEdit(), Qt::Key_Escape);
    EXPECT_FALSE(List()->isVisible());
    EXPECT_TRUE(window.isVisible()) << "Escape closes the list first";
    QTest::keyClick(choice->lineEdit(), Qt::Key_Backspace);
    EXPECT_TRUE(List()->isVisible());
    Type("x");
    EXPECT_FALSE(List()->isVisible()) << "nothing has this text";
    QTest::keyClick(choice->lineEdit(), Qt::Key_Backspace);
    QTest::keyClick(choice->lineEdit(), Qt::Key_Down);
    QTest::keyClick(choice->lineEdit(), Qt::Key_Return);
    EXPECT_EQ(choice->currentIndex(), 1);
    EXPECT_TRUE(window.isVisible());
    // The same entry again
    choice->lineEdit()->selectAll();
    Type("steel");
    QTest::mouseClick(List()->viewport(), Qt::LeftButton, {}, List()->visualItemRect(List()->item(0)).center());
    EXPECT_EQ(choice->currentText(), QStringLiteral("Steel"));
}

TEST_F(ChoiceSearchTest, TheListGoesAboveWhereThereIsMoreRoom) {
    choice->parentWidget()->layout()->removeWidget(choice);
    choice->setGeometry(10, 160, 200, 30);
    Type("e");
    EXPECT_LE(List()->geometry().bottom(), choice->geometry().top());
    EXPECT_TRUE(window.rect().contains(List()->geometry()));
}

} // namespace
