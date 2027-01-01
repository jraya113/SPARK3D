// How dialogs behave on a tablet, tried with the mouse events that Qt makes from touches.
#include "spark3d/ui/desktop/touch_dialogs.hpp"

#include <gtest/gtest.h>

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QTableWidget>
#include <QTest>
#include <QVBoxLayout>

#include <utility>

namespace {

using spark3d::ui::desktop::AboveKeyboard;
using spark3d::ui::desktop::FromPixels;
using spark3d::ui::desktop::PressBack;
using spark3d::ui::desktop::TouchDialogs;

class TouchDialogsTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto* column = new QVBoxLayout(&dialog);
        list.addItems({QStringLiteral("On a server"), QStringLiteral("In Google Drive")});
        column->addWidget(&list);
        column->addWidget(&text);
        column->addWidget(&several);
        column->addWidget(&button);
        button.setFocus();
    }
    void Show() {
        dialog.show();
        dialog.activateWindow();
        ASSERT_TRUE(QTest::qWaitForWindowExposed(&dialog));
        ASSERT_TRUE(QTest::qWaitForWindowActive(&dialog)) << "fields get the keyboard only in the active window";
    }

    bool isOpenOverModel = false;
    bool isTyping = false; // Whether the keyboard is open
    QRect keyboard;
    int asked = 0;
    const TouchDialogs touch{*qApp, [this]() {
        ++asked;
        return std::exchange(isOpenOverModel, false);
    }, [this]() { return isTyping; }, [this]() { return keyboard; }};
    QDialog dialog;
    QComboBox list;
    QLineEdit text;
    QPlainTextEdit several;
    QPushButton button;
};

TEST_F(TouchDialogsTest, AListStaysOpenWhenTheFingerIsLifted) {
    Show();
    const QPoint middle = list.rect().center();
    QTest::mousePress(&list, Qt::LeftButton, {}, middle);
    EXPECT_FALSE(list.view()->isVisible());
    QTest::qWait(QApplication::doubleClickInterval() + 100); // From here on, Qt's own way closes the list again.
    QTest::mouseRelease(&list, Qt::LeftButton, {}, middle);
    ASSERT_TRUE(QTest::qWaitFor([this]() { return list.view()->isVisible(); }));
    QTest::qWait(QApplication::doubleClickInterval() + 100);
    EXPECT_TRUE(list.view()->isVisible());

    auto* view = list.view();
    QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->visualRect(view->model()->index(1, 0)).center());
    EXPECT_TRUE(QTest::qWaitFor([view]() { return !view->isVisible(); }));
    EXPECT_EQ(list.currentIndex(), 1);
}

TEST_F(TouchDialogsTest, AButtonWaitsUntilTheKeyboardHasClosed) {
    int clicks = 0;
    QObject::connect(&button, &QPushButton::clicked, &dialog, [&clicks]() { ++clicks; });
    Show();
    const QPoint middle = button.rect().center();
    QTest::mouseClick(&button, Qt::LeftButton, {}, middle);
    EXPECT_EQ(clicks, 1) << "nothing to wait for";

    isTyping = true;
    QTest::mouseClick(&button, Qt::LeftButton, {}, middle);
    EXPECT_EQ(clicks, 1);
    EXPECT_TRUE(QTest::qWaitFor([&clicks]() { return clicks == 2; }));

    QTest::mousePress(&button, Qt::LeftButton, {}, middle);
    QTest::mouseRelease(&button, Qt::LeftButton, {}, {-20, -20});
    button.setEnabled(false);
    QTest::mouseClick(&button, Qt::LeftButton, {}, middle);
    QTest::qWait(1000);
    EXPECT_EQ(clicks, 2) << "the finger left it, or it is off";
}

TEST_F(TouchDialogsTest, AButtonActsOnTheWordThatWasUnderlined) {
    QString taken;
    QObject::connect(&button, &QPushButton::clicked, &dialog, [this, &taken]() { taken = text.text(); });
    QObject::connect(&text, &QLineEdit::textChanged, &button, [this](const QString& now) { button.setEnabled(!now.isEmpty()); });
    button.setEnabled(false);
    Show();
    text.setFocus();
    isTyping = true;
    QInputMethodEvent underlined(QStringLiteral("Bracket"), {});
    QApplication::sendEvent(&text, &underlined);
    ASSERT_TRUE(text.text().isEmpty());
    QTest::mousePress(&button, Qt::LeftButton, {}, button.rect().center());
    QInputMethodEvent finished; // What Android's keyboard does when it loses its field
    finished.setCommitString(QStringLiteral("Bracket"));
    QApplication::sendEvent(&text, &finished);
    QTest::mouseRelease(&button, Qt::LeftButton, {}, button.rect().center());
    EXPECT_TRUE(QTest::qWaitFor([&taken]() { return taken == QStringLiteral("Bracket"); }));
}

TEST_F(TouchDialogsTest, AListStaysClosedWhenTheFingerLeavesItOrItIsOff) {
    Show();
    QTest::mousePress(&list, Qt::LeftButton, {}, list.rect().center());
    QTest::mouseRelease(&list, Qt::LeftButton, {}, {-20, -20});
    QTest::qWait(50);
    EXPECT_FALSE(list.view()->isVisible());
    list.setEnabled(false);
    QTest::mouseClick(&list, Qt::LeftButton, {}, list.rect().center());
    QTest::qWait(50);
    EXPECT_FALSE(list.view()->isVisible());
}

TEST_F(TouchDialogsTest, ADialogGoesUpForTypingAndHasAFrame) {
    Show();
    dialog.move(100, 250);
    QTest::qWait(50);
    EXPECT_EQ(dialog.y(), 250); // Nothing to type yet
    auto* frame = dialog.findChild<QWidget*>(QStringLiteral("touchDialogFrame"));
    ASSERT_NE(frame, nullptr);
    EXPECT_EQ(frame->geometry(), dialog.rect());

    text.setFocus();
    const int top = dialog.screen()->availableGeometry().top();
    EXPECT_TRUE(QTest::qWaitFor([&]() { return dialog.frameGeometry().top() == top; })) << dialog.frameGeometry().top() << ", not " << top;
    dialog.resize(dialog.width() + 40, dialog.height() + 40);
    EXPECT_TRUE(QTest::qWaitFor([&]() { return frame->geometry() == dialog.rect(); }));
    // The mark at the cursor is drawn again, and so goes, when something else is touched, not in the field itself.
    int marks = 0;
    const auto count = QObject::connect(QGuiApplication::inputMethod(), &QInputMethod::cursorRectangleChanged, [&marks]() { ++marks; });
    QTest::mousePress(&button, Qt::LeftButton);
    EXPECT_EQ(marks, 1);
    QTest::mouseRelease(&button, Qt::LeftButton);
    text.hide();
    several.setFocus(); // A field with several lines counts too.
    EXPECT_TRUE(several.inputMethodQuery(Qt::ImHints).toInt() & Qt::ImhNoTextHandles); // It gets no mark to begin with.
    EXPECT_FALSE(text.inputMethodHints() & Qt::ImhNoTextHandles);
    marks = 0;
    QTest::mouseClick(&button, Qt::LeftButton);
    EXPECT_EQ(marks, 1);
    QObject::disconnect(count);
    QTest::mouseClick(&button, Qt::LeftButton); // The frame lets touches through.
    EXPECT_TRUE(button.hasFocus());
}

TEST_F(TouchDialogsTest, ADialogIsLowerWhileTheKeyboardIsOpenAndShowsTheCell) {
    QTableWidget table(12, 1);
    for (int row = 0; row < table.rowCount(); ++row) {
        table.setItem(row, 0, new QTableWidgetItem(QStringLiteral("Cell")));
    }
    several.hide();
    static_cast<QVBoxLayout*>(dialog.layout())->insertWidget(0, &table);
    dialog.resize(400, 600);
    Show();
    const int top = dialog.screen()->availableGeometry().top();
    const auto isAboveKeyboard = [&]() {
        const auto* field = QApplication::focusWidget();
        return dialog.geometry().bottom() < keyboard.top() && button.mapToGlobal(QPoint(0, button.height())).y() <= keyboard.top() && field &&
               table.viewport()->isAncestorOf(field) && table.viewport()->rect().contains(field->geometry().center());
    };
    table.setCurrentCell(11, 0);
    table.editItem(table.item(11, 0));
    keyboard = QRect(0, top + 350, 1000, 300); // Android tells it only once the keyboard is there.
    emit QGuiApplication::inputMethod()->keyboardRectangleChanged();
    EXPECT_TRUE(QTest::qWaitFor(isAboveKeyboard)) << dialog.height();
    keyboard.setTop(top + 300); // Now with a line of suggestions
    emit QGuiApplication::inputMethod()->keyboardRectangleChanged();
    EXPECT_TRUE(QTest::qWaitFor(isAboveKeyboard)) << dialog.height();

    const QRect open = std::exchange(keyboard, QRect()); // From one field to the next
    emit QGuiApplication::inputMethod()->keyboardRectangleChanged();
    QTest::qWait(100);
    keyboard = open;
    emit QGuiApplication::inputMethod()->keyboardRectangleChanged();
    QTest::qWait(900);
    EXPECT_LE(dialog.height(), 300);
    keyboard = QRect();
    emit QGuiApplication::inputMethod()->keyboardRectangleChanged();
    EXPECT_TRUE(QTest::qWaitFor([&]() { return dialog.height() == 600; })) << dialog.height();
    dialog.hide();
    dialog.layout()->removeWidget(&table);
    table.setParent(nullptr);
}

TEST_F(TouchDialogsTest, ADialogGoesBackDownWhenTheKeyboardCloses) {
    Show();
    const int top = dialog.screen()->availableGeometry().top();
    dialog.move(100, top + 250);
    QTest::qWait(50);
    const QRect before = dialog.geometry();
    const auto tell = []() { emit QGuiApplication::inputMethod()->visibleChanged(); };
    text.setFocus();
    isTyping = true;
    tell();
    ASSERT_TRUE(QTest::qWaitFor([&]() { return dialog.frameGeometry().top() == top; }));
    several.setFocus(); // On to the next field, for which the keyboard closes a moment
    isTyping = false;
    tell();
    QTest::qWait(100);
    isTyping = true;
    tell();
    QTest::qWait(900);
    EXPECT_EQ(dialog.frameGeometry().top(), top);
    isTyping = false;
    tell();
    EXPECT_TRUE(QTest::qWaitFor([&]() { return dialog.geometry() == before; })) << dialog.y();
    QTest::qWait(100);
    EXPECT_EQ(dialog.geometry(), before) << "it stays there, although the field still has the focus";
}

TEST_F(TouchDialogsTest, AHintGoesWhileAWordIsUnderlined) {
    const QString hint = QStringLiteral("Write a comment");
    several.setPlaceholderText(hint);
    Show();
    several.setFocus();
    const auto type = [this](const QString& underlined, const QString& finished) {
        QInputMethodEvent event(underlined, {});
        event.setCommitString(finished);
        QApplication::sendEvent(&several, &event);
    };
    type(QStringLiteral("Rou"), {});
    EXPECT_TRUE(several.placeholderText().isEmpty());
    type(QStringLiteral("Round"), {});
    type({}, {}); // Taken back
    EXPECT_EQ(several.placeholderText(), hint);
    type(QStringLiteral("Round"), {});
    type({}, QStringLiteral("Round"));
    EXPECT_EQ(several.toPlainText(), QStringLiteral("Round"));
    EXPECT_EQ(several.placeholderText(), hint) << "for when the text is deleted";
}

TEST_F(TouchDialogsTest, TheBackButtonClosesWhatIsInFront) {
    QMainWindow main;
    main.show();
    main.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&main));
    isOpenOverModel = true;
    EXPECT_TRUE(PressBack());
    EXPECT_FALSE(isOpenOverModel);
    EXPECT_FALSE(PressBack()) << "now the app goes into the background";
    EXPECT_EQ(asked, 2);

    QWidget about; // Not a dialog, like the About window
    about.show();
    about.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&about));
    EXPECT_TRUE(PressBack());
    EXPECT_TRUE(QTest::qWaitFor([&]() { return !about.isVisible(); }));
    EXPECT_EQ(asked, 2);

    dialog.setModal(true);
    Show();
    QMenu menu(&dialog);
    menu.addAction(QStringLiteral("Entry"));
    menu.popup(dialog.pos());
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&menu));
    EXPECT_TRUE(PressBack());
    EXPECT_TRUE(QTest::qWaitFor([&]() { return !menu.isVisible(); }));
    EXPECT_TRUE(dialog.isVisible());

    text.setFocus();
    EXPECT_TRUE(PressBack());
    EXPECT_TRUE(QTest::qWaitFor([&]() { return !dialog.isVisible(); }));
    EXPECT_EQ(dialog.result(), QDialog::Rejected);

    dialog.show();
    main.activateWindow(); // The dialog still keeps every key from it.
    QTest::qWait(50);
    EXPECT_TRUE(PressBack());
    EXPECT_TRUE(QTest::qWaitFor([&]() { return !dialog.isVisible(); }));
    EXPECT_TRUE(main.isVisible());
    EXPECT_EQ(asked, 2);
}

TEST(AboveKeyboardTest, CountsLikeWindowsDo) {
    // A tablet of 2560 x 1800 pixels with two of them to a unit
    EXPECT_EQ(FromPixels(QRectF(0, 1100, 2560, 700), 2.0), QRect(0, 550, 1280, 350));
    EXPECT_TRUE(FromPixels(QRectF(), 2.0).isEmpty());
}

TEST(AboveKeyboardTest, MovesADialogUpAndMakesItLowerOnlyWhenItMust) {
    const QRect dialog(100, 200, 480, 300);
    EXPECT_EQ(AboveKeyboard(dialog, 20, 600), dialog); // The keyboard starts below it.
    EXPECT_EQ(AboveKeyboard(dialog, 20, 400), QRect(100, 100, 480, 300));
    EXPECT_EQ(AboveKeyboard(dialog, 20, 270), QRect(100, 20, 480, 250));
}

} // namespace
