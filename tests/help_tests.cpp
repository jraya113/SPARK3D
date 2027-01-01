#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/help/about_window.hpp"
#include "spark3d/ui/help/ask_window.hpp"
#include "spark3d/ui/help/help_popup.hpp"
#include "spark3d/ui/help/manual.hpp"
#include "spark3d/ui/help/manual_question.hpp"
#include "spark3d/ui/help/manual_window.hpp"
#include "spark3d/ui/help/plain_labels.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/shell/command_registry.hpp"
#include "spark3d/ui/tablet/tablet_workspace.hpp"

#include <gtest/gtest.h>

#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHelpEvent>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QMovie>
#include <QPushButton>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTextFragment>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <set>

using namespace spark3d;
using ui::desktop::DesktopWorkspace;
using ui::help::AboutData;
using ui::help::AboutMarkdown;
using ui::help::AnswerQuestion;
using ui::help::AskWindow;
using ui::help::HelpPopup;
using ui::help::LicenseText;
using ui::help::Manual;
using ui::help::ManualWindow;
using ui::help::OpenAbout;
using ui::help::QuestionListener;
using ui::help::Topic;
using ui::tablet::TabletBridge;
using ui::tablet::TabletWorkspace;

namespace {

/// Takes the files that would open in another program.
class OpenedFiles : public QObject {
    Q_OBJECT
public:
    QStringList files;
public Q_SLOTS:
    void Open(const QUrl& url) { files << url.toLocalFile(); }
};

/// Every command needs a description that a pop-up can show.
void ExpectDescribed(const QString& id) {
    const Topic* topic = Manual::Instance().Find(id);
    ASSERT_NE(topic, nullptr) << "the manual has no section for " << id.toStdString();
    EXPECT_FALSE(topic->summary.isEmpty()) << id.toStdString();
    EXPECT_FALSE(topic->icon.isEmpty()) << id.toStdString();
}

/// The targets that the manual window can scroll to.
std::set<QString> Anchors(const ManualWindow& window) {
    std::set<QString> out;
    const auto* document = window.findChild<QTextBrowser*>()->document();
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            for (const auto& name : it.fragment().charFormat().anchorNames()) {
                out.insert(name);
            }
        }
    }
    return out;
}

ManualWindow* OpenWindow() {
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* manual = qobject_cast<ManualWindow*>(widget); manual && manual->isVisible()) {
            return manual;
        }
    }
    return nullptr;
}

/// Stands in for the microphone.
class FakeListener final : public QuestionListener {
public:
    FakeListener() : QuestionListener(nullptr) {}
    QString Start() override {
        on = problem.isEmpty();
        return problem;
    }
    void Stop() override { on = false; }
    void Say(const QString& words) {
        emit Thinking();
        emit Heard(words);
    }

    QString problem;
    bool on = false;
};

AskWindow* OpenAskWindow() {
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* ask = qobject_cast<AskWindow*>(widget); ask && ask->isVisible()) {
            return ask;
        }
    }
    return nullptr;
}

class HelpTest : public ::testing::Test {
protected:
    HelpTest() {
        desktop.resize(1500, 850);
        desktop.move(0, 0);
        desktop.show();
        QApplication::processEvents();
        popup = desktop.findChild<HelpPopup*>();
    }
    ~HelpTest() override {
        if (auto* window = OpenWindow()) {
            window->close();
            QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
    }

    /// Lets the mouse rest on a widget, as Qt reports it after its delay.
    static void Rest(QWidget* widget, const QPoint& at) {
        QCursor::setPos(widget->mapToGlobal(at));
        QHelpEvent event(QEvent::ToolTip, at, widget->mapToGlobal(at));
        QApplication::sendEvent(widget, &event);
    }
    static void Rest(QWidget* widget) { Rest(widget, widget->rect().center()); }

    QToolButton* Button(const char* name) { return desktop.findChild<QToolButton*>(QString::fromLatin1(name)); }

    void ClickLink() {
        auto* link = popup->findChild<QLabel*>(QStringLiteral("helpLink"));
        QCursor::setPos(link->mapToGlobal(link->rect().center()));
        QTest::mouseClick(link, Qt::LeftButton);
    }

    document::DocumentSession session;
    DesktopWorkspace desktop{session};
    HelpPopup* popup = nullptr;
};

TEST_F(HelpTest, ThePopUpOfAPanelLeavesItsButtonsFree) {
    QDialog panel(&desktop);
    panel.setGeometry(600, 300, 260, 200);
    auto* column = new QVBoxLayout(&panel);
    auto* choice = new QToolButton(&panel);
    choice->setObjectName(QStringLiteral("extrudeButton"));
    column->addWidget(choice);
    column->addStretch();
    panel.show();
    QApplication::processEvents();
    Rest(choice);
    ASSERT_TRUE(QTest::qWaitFor([this]() { return popup->isVisible(); }));
    const QRect shown(popup->mapToGlobal(QPoint()), popup->size());
    EXPECT_FALSE(shown.intersects(QRect(panel.mapToGlobal(QPoint()), panel.size())));
}

TEST(PlainLabelsTest, NamesWithTagsOpenNoPictures) {
    const QTemporaryDir folder;
    const QString file = folder.filePath(QStringLiteral("picture.png"));
    QImage picture(300, 300, QImage::Format_RGB32);
    picture.fill(Qt::red);
    ASSERT_TRUE(picture.save(file));
    const QString name = QStringLiteral("<img src=\"%1\">").arg(file);
    const auto isRed = [](const QImage& image) {
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y) == QColor(Qt::red)) {
                    return true;
                }
            }
        }
        return false;
    };
    const auto shows = [&](QLabel& label) {
        label.show();
        return isRed(label.grab().toImage());
    };
    {
        QLabel label(name); // What Qt does without the help of the app
        ASSERT_TRUE(shows(label));
    }
    spark3d::ui::help::KeepLabelsPlain(*QCoreApplication::instance());
    QLabel early(name);
    EXPECT_FALSE(shows(early));
    early.setText(name + name); // Also later texts
    EXPECT_FALSE(shows(early));

    QWidget page;
    auto* column = new QVBoxLayout(&page);
    auto* wrapped = new QLabel(name, &page);
    wrapped->setWordWrap(true);
    column->addWidget(wrapped);
    page.show();
    EXPECT_FALSE(isRed(page.grab().toImage()));

    QMessageBox box(QMessageBox::Warning, QStringLiteral("Open"), name);
    box.setInformativeText(name);
    box.show();
    EXPECT_FALSE(isRed(box.grab().toImage()));

    for (const QString& tip : {name, name + name}) {
        QToolTip::showText(QPoint(5, 5), tip, &page);
        for (QWidget* window : QApplication::topLevelWidgets()) {
            if (window->inherits("QTipLabel")) {
                EXPECT_FALSE(isRed(window->grab().toImage()));
            }
        }
    }
    QToolTip::hideText();

    QLabel wanted;
    wanted.setTextFormat(Qt::RichText);
    wanted.setText(name);
    EXPECT_TRUE(shows(wanted));
}

/// Otherwise Qt decides by the text, and a name in a file could make it load a picture.
TEST(PlainLabelsTest, TouchInterfacesSayWhatTheirTextsAre) {
    const QRegularExpression start(QStringLiteral("\\b(Text|Label)\\s*\\{"));
    int texts = 0;
    for (const char* folder : {"/ui/tablet/qml", "/ui/phone/qml"}) {
        QDirIterator files(QStringLiteral(SPARK3D_SOURCE_DIR) + QLatin1String(folder), {QStringLiteral("*.qml")}, QDir::Files);
        while (files.hasNext()) {
            QFile file(files.next());
            ASSERT_TRUE(file.open(QIODevice::ReadOnly));
            const QString all = QString::fromUtf8(file.readAll());
            for (auto found = start.globalMatch(all); found.hasNext(); ++texts) {
                const auto at = found.next().capturedEnd();
                qsizetype end = at;
                for (int depth = 1; end < all.size() && depth > 0; ++end) {
                    depth += all[end] == QLatin1Char('{') ? 1 : all[end] == QLatin1Char('}') ? -1 : 0;
                }
                EXPECT_TRUE(all.mid(at, end - at).contains(QLatin1String("textFormat:")))
                    << file.fileName().toStdString() << ", line " << all.left(at).count(QLatin1Char('\n')) + 1;
            }
        }
    }
    EXPECT_GT(texts, 40);
}

TEST(ManualTest, EveryIdLeadsToOnePlaceAndEveryIconExists) {
    std::set<QString> ids;
    const auto& topics = Manual::Instance().Topics();
    ASSERT_GT(topics.size(), 100);
    for (const auto& topic : topics) {
        for (const auto& id : topic.ids) {
            EXPECT_TRUE(ids.insert(id).second) << id.toStdString() << " is used twice";
        }
        if (topic.level == 4) {
            EXPECT_FALSE(topic.summary.isEmpty()) << topic.title.toStdString();
            EXPECT_LE(topic.summary.size(), 160) << topic.title.toStdString() << " is too long for a pop-up";
            EXPECT_FALSE(ui::icons::FindIcon(topic.icon).isEmpty()) << topic.title.toStdString();
        }
    }
}

TEST(ManualTest, LinksAndPicturesInTheTextExist) {
    static const QRegularExpression kLink(QStringLiteral("\\]\\(([^)]+)\\)"));
    QFile list(QStringLiteral(":/spark3d/ui/help/videos.csv"));
    ASSERT_TRUE(list.open(QIODevice::ReadOnly));
    const QString recorded = QString::fromUtf8(list.readAll());
    int links = 0;
    for (auto it = kLink.globalMatch(Manual::Instance().Markdown()); it.hasNext(); ++links) {
        const QString target = it.next().captured(1);
        if (target.startsWith(QLatin1Char('#'))) {
            EXPECT_NE(Manual::Instance().Find(target.sliced(1)), nullptr) << target.toStdString();
        } else if (target.startsWith(QStringLiteral("watch/"))) {
            EXPECT_TRUE(recorded.contains(target.sliced(6) + QLatin1Char(';'))) << target.toStdString();
        } else if (!target.startsWith(QStringLiteral("https://"))) { // The browser opens those
            EXPECT_TRUE(QFile::exists(QStringLiteral(":/spark3d/ui/help/") + target)) << target.toStdString();
        }
    }
    EXPECT_GT(links, 10);
}

TEST(ManualTest, StepsNameTheKeysOfTheirCommands) {
    QFile file(QStringLiteral(":/spark3d/ui/help/manual.md"));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    static const QRegularExpression kKey(QStringLiteral("\\{key:([^}]+)\\}"));
    int found = 0;
    for (auto it = kKey.globalMatch(QString::fromUtf8(file.readAll())); it.hasNext(); ++found) {
        const QString id = it.next().captured(1);
        EXPECT_FALSE(ui::shell::StandardKeysOf(id.toStdString()).empty()) << id.toStdString() << " has no keys";
        EXPECT_NE(Manual::Instance().Find(id), nullptr) << id.toStdString();
    }
    EXPECT_GT(found, 50);
    const QString shown = Manual::Instance().Markdown();
    EXPECT_FALSE(shown.contains(QStringLiteral("{key:")));
    EXPECT_TRUE(shown.contains(QStringLiteral("3D Model > Extrude (**E**)")));
    EXPECT_EQ(Manual::Instance().Find(QStringLiteral("baseViewsButton"))->shortcut, QStringLiteral("BV")) << "It is not in the registry";
}

TEST(ManualTest, PlaysItsVideos) {
    ManualWindow window;
    window.show();
    auto* text = window.findChild<QTextBrowser*>();
    int videos = 0;
    for (QDirIterator it(QStringLiteral(":/spark3d/ui/help/videos")); it.hasNext(); ++videos) {
        const QString name = QStringLiteral("videos/") + QFileInfo(it.next()).fileName();
        EXPECT_TRUE(Manual::Instance().Markdown().contains(QStringLiteral("](%1)").arg(name))) << name.toStdString();
        Q_EMIT text->anchorClicked(QUrl(name));
        const auto open = window.findChildren<QWidget*>(QStringLiteral("manualVideo"));
        ASSERT_EQ(open.size(), 1) << name.toStdString(); // The next video takes the place of the last one.
        auto* movie = open.front()->findChild<QMovie*>();
        ASSERT_NE(movie, nullptr);
        EXPECT_TRUE(movie->isValid()) << name.toStdString();
        EXPECT_EQ(movie->frameRect().size(), QSize(1200, 720)) << name.toStdString();
        EXPECT_GT(movie->frameCount(), 20) << name.toStdString();
        EXPECT_EQ(movie->state(), QMovie::Running);
        QTest::mouseClick(open.front()->findChild<QPushButton*>(QStringLiteral("playVideo")), Qt::LeftButton);
        EXPECT_EQ(movie->state(), QMovie::Paused);
    }
    EXPECT_GT(videos, 0);
    QTest::keyClick(window.findChild<QWidget*>(QStringLiteral("manualVideo")), Qt::Key_Escape);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_EQ(window.findChild<QWidget*>(QStringLiteral("manualVideo")), nullptr);
}

TEST(ManualTest, EveryRecordedVideoHasALink) {
    QFile list(QStringLiteral(":/spark3d/ui/help/videos.csv"));
    ASSERT_TRUE(list.open(QIODevice::ReadOnly));
    const auto lines = QString::fromUtf8(list.readAll()).trimmed().split(QLatin1Char('\n'));
    ASSERT_GT(lines.size(), 1);
    for (const auto& line : lines.sliced(1)) {
        const auto cells = line.trimmed().split(QLatin1Char(';'));
        ASSERT_EQ(cells.size(), 3) << line.toStdString();
        EXPECT_FALSE(cells[1].isEmpty()) << line.toStdString();
        EXPECT_TRUE(cells[2].isEmpty() || cells[2].startsWith(QStringLiteral("https://"))) << line.toStdString();
        EXPECT_TRUE(Manual::Instance().Markdown().contains(QStringLiteral("](watch/%1)").arg(cells[0]))) << line.toStdString();
    }
}

#if !defined(Q_OS_ANDROID)
TEST(ManualTest, OpensARecordedVideoFromTheChosenFolder) {
    const QTemporaryDir settings;
    const QTemporaryDir videos;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    ASSERT_TRUE(QDir(videos.path()).mkdir(QStringLiteral("Desktop")));
    const QString page = videos.filePath(QStringLiteral("Desktop/SPK-D-018 Frame.html"));
    for (const auto& name : {page, videos.filePath(QStringLiteral("Desktop/SPK-D-018 Frame.mp4"))}) {
        QFile file(name);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    }
    OpenedFiles opened;
    QDesktopServices::setUrlHandler(QStringLiteral("file"), &opened, "Open");
    ManualWindow window;
    window.show();
    auto* text = window.findChild<QTextBrowser*>();

    // Without a folder it asks, and can be left.
    bool asked = false;
    QTimer::singleShot(0, &window, [&]() {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        ASSERT_NE(box, nullptr);
        asked = box->text().contains(QStringLiteral("SPK-D-018"));
        box->button(QMessageBox::Cancel)->click();
    });
    Q_EMIT text->anchorClicked(QUrl(QStringLiteral("watch/SPK-D-018")));
    EXPECT_TRUE(asked);
    EXPECT_TRUE(opened.files.isEmpty());

    QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Desktop")).setValue(QStringLiteral("manual/videoFolder"), videos.path());
    Q_EMIT text->anchorClicked(QUrl(QStringLiteral("watch/SPK-D-018")));
    EXPECT_EQ(opened.files, QStringList{page}) << "the page with the steps comes before the plain video";
    QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
}
#endif

TEST(ManualTest, WindowCanScrollToEveryTopic) {
    const ManualWindow window;
    const auto anchors = Anchors(window);
    for (const auto& topic : Manual::Instance().Topics()) {
        for (const auto& id : topic.ids) {
            EXPECT_TRUE(anchors.contains(id)) << id.toStdString();
        }
    }
}

TEST(ManualTest, WindowScrollsAndSearches) {
    ManualWindow window;
    window.show();
    window.GoTo(QStringLiteral("model.chamfer"));
    QTest::qWait(50);
    EXPECT_EQ(window.CurrentTopic(), QStringLiteral("chamferButton"));
    auto* text = window.findChild<QTextBrowser*>();
    EXPECT_GT(text->verticalScrollBar()->value(), 1000);
    EXPECT_TRUE(text->cursorForPosition(QPoint(120, 20)).block().text().contains(QStringLiteral("Chamfer")))
        << text->cursorForPosition(QPoint(120, 20)).block().text().toStdString();
    window.GoTo(QStringLiteral("no such topic"));
    QTest::qWait(50);
    EXPECT_EQ(text->verticalScrollBar()->value(), 0);

    auto* search = window.findChild<QLineEdit*>();
    QTest::keyClicks(search, QStringLiteral("interfer"));
    QTest::keyClick(search, Qt::Key_Return);
    EXPECT_EQ(window.CurrentTopic(), QStringLiteral("interferenceButton"));
    int shown = 0;
    for (QTreeWidgetItemIterator it(window.findChild<QTreeWidget*>(), QTreeWidgetItemIterator::NotHidden); *it; ++it) {
        ++shown;
    }
    EXPECT_GT(shown, 0);
    EXPECT_LT(shown, 15);
}

TEST(ManualTest, QuestionsLeadToTheSectionThatAnswersThem) {
    struct Case {
        const char* question;
        const char* about;
        const char* topic; // Null when nothing fits
    };
    for (const auto& [question, about, topic] : std::initializer_list<Case>{
             {"How do I use this?", "extrudeButton", "Extrude"},
             {"What does it do?", "filletButton", "Fillet"},
             {"How deep can it go?", "holeButton", "Hole"},
             {"How do I set the taper?", "extrudeButton", "Extrude"},
             {"How do I make a fillet?", "extrudeButton", "Fillet"},
             {"How do I round an edge?", "", "Fillet"},
             {"fill it", "", "Fillet"},
             {"How do I make a fill\u00e9?", "extrudeButton", "Fillet"},
             {"How do I make filets?", "", "Fillet"},
             {"How do I hollow out a part?", "", "Shell"},
             {"How do I export to STL?", "", "Export STL"},
             {"How do I import a STEP file?", "", "Import"},
             {"How do I add a dimension to a drawing?", "", "Drawing Dimension"},
             {"How do I bend sheet metal?", "", "Bend"},
             {"How do I rotate the model?", "", "Orbit"},
             {"What are the keyboard shortcuts?", "", "Keyboard shortcuts"},
             {"How do I install CalculiX?", "", "CalculiX"},
             {"What is the weather in Boston?", "", nullptr},
             {"Bananas and purple elephants", "filletButton", nullptr},
         }) {
        const auto answer = AnswerQuestion(QString::fromUtf8(question), QString::fromUtf8(about));
        EXPECT_FALSE(answer.openManual) << question;
        EXPECT_EQ(answer.topic ? answer.topic->title.toStdString() : "nothing", topic ? topic : "nothing") << question;
    }
    for (const char* words : {"Open the manual", "take me to the user manual", "Manual.", "Can you show me this in the manual?"}) {
        const auto answer = AnswerQuestion(QString::fromUtf8(words), QStringLiteral("shellButton"));
        EXPECT_TRUE(answer.openManual) << words;
        ASSERT_NE(answer.topic, nullptr) << words;
        EXPECT_EQ(answer.topic->title, QStringLiteral("Shell")) << words;
    }
    EXPECT_FALSE(AnswerQuestion(QStringLiteral("How do I open a file?")).openManual);
}

TEST(ManualTest, EveryRegisteredCommandIsDescribed) {
    for (const auto& command : ui::shell::CommandRegistry::Instance().AllCommands()) {
        ExpectDescribed(QString::fromStdString(command.id));
    }
}

TEST_F(HelpTest, EveryDesktopIconIsDescribed) {
    int checked = 0;
    for (const auto* button : desktop.findChildren<QToolButton*>()) {
        // Folded panels only open their commands. Qt's own buttons, as in a dock's title, are subclasses.
        if (!button->icon().isNull() && !button->text().contains(QChar(0x25be)) &&
            button->metaObject() == &QToolButton::staticMetaObject) {
            EXPECT_FALSE(button->objectName().isEmpty()) << button->text().toStdString();
            ExpectDescribed(button->objectName());
            ++checked;
        }
    }
    EXPECT_GT(checked, 120);
    checked = 0;
    for (const auto* menu : desktop.findChildren<QMenu*>()) {
        for (const auto* action : menu->actions()) {
            if (!action->isSeparator() && !action->text().isEmpty() &&
                (action->objectName().endsWith(QLatin1String("Action")) ||
                 action->objectName().startsWith(QLatin1String("menu.")))) {
                ExpectDescribed(action->objectName());
                ++checked;
            }
        }
    }
    EXPECT_EQ(checked, 28);
    for (const char* name : {"selectionFilter", "materialChoice", "appearanceChoice", "commandSearch", "viewCube"}) {
        EXPECT_NE(desktop.findChild<QWidget*>(QString::fromLatin1(name)), nullptr) << name;
        ExpectDescribed(QString::fromLatin1(name));
    }
}

TEST_F(HelpTest, PopupDescribesTheIconAndItsLinkOpensThatSection) {
    Rest(Button("extrudeButton"));
    ASSERT_TRUE(popup->isVisible());
    EXPECT_EQ(popup->CurrentTopic(), QStringLiteral("extrudeButton"));
    EXPECT_TRUE(popup->findChild<QLabel*>(QStringLiteral("helpText"))->text().contains(QStringLiteral("solid")));
    EXPECT_EQ(popup->findChild<QLabel*>(QStringLiteral("helpShortcut"))->text(), QStringLiteral("E"));

    ClickLink();
    EXPECT_FALSE(popup->isVisible());
    const auto* manual = OpenWindow();
    ASSERT_NE(manual, nullptr);
    EXPECT_EQ(manual->CurrentTopic(), QStringLiteral("extrudeButton"));
}

TEST_F(HelpTest, PopupShowsTheKeysOfEveryCommandThatHasSome) {
    const auto keysOf = [](const QObject& control) {
        const QString command = control.property("command").toString();
        return QString::fromStdString(std::string(ui::shell::StandardKeysOf((command.isEmpty() ? control.objectName() : command).toStdString())));
    };
    const auto* shown = popup->findChild<QLabel*>(QStringLiteral("helpShortcut"));
    int buttons = 0;
    for (auto* button : desktop.findChildren<QToolButton*>()) {
        if (!keysOf(*button).isEmpty() && Manual::Instance().Find(button->objectName())) {
            popup->hide();
            Rest(button);
            EXPECT_TRUE(popup->isVisible()) << button->objectName().toStdString();
            EXPECT_FALSE(shown->text().isEmpty()) << button->objectName().toStdString();
            ++buttons;
        }
    }
    EXPECT_GT(buttons, 40);
    int entries = 0;
    for (auto* menu : desktop.findChildren<QMenu*>()) {
        const auto actions = menu->actions();
        if (std::none_of(actions.begin(), actions.end(), [&](const auto* action) { return !keysOf(*action).isEmpty(); })) {
            continue;
        }
        menu->popup(QPoint(10, 60)); // A closed menu has no places to rest on.
        for (auto* action : actions) {
            if (!keysOf(*action).isEmpty()) {
                popup->hide();
                Rest(menu, menu->actionGeometry(action).center());
                EXPECT_TRUE(popup->isVisible()) << action->objectName().toStdString();
                EXPECT_FALSE(shown->text().isEmpty()) << action->objectName().toStdString();
                ++entries;
            }
        }
        menu->close();
    }
    EXPECT_GT(entries, 5);
}

TEST_F(HelpTest, PopupStaysWhileTheMouseGoesToTheLink) {
    auto* button = Button("holeButton");
    Rest(button);
    const QRect area = popup->geometry();
    const QPoint from = button->mapToGlobal(button->rect().center());
    const QPoint to = area.center();
    EXPECT_FALSE(area.intersects(QRect(button->mapToGlobal(QPoint()), button->size())));
    for (int step = 0; step <= 8; ++step) {
        QCursor::setPos(from + (to - from) * step / 8);
        QTest::qWait(150);
        ASSERT_TRUE(popup->isVisible()) << "step " << step;
    }
    QCursor::setPos(area.topRight() + QPoint(300, 200));
    QTest::qWait(200);
    EXPECT_TRUE(popup->isVisible()) << "a short slip must not close it";
    QTest::qWait(700);
    EXPECT_FALSE(popup->isVisible());
}

TEST_F(HelpTest, PopupListensToAQuestionAndShowsTheAnswer) {
    FakeListener microphone;
    Rest(Button("extrudeButton"));
    const auto* icon = popup->findChild<QLabel*>(QStringLiteral("helpAskIcon"));
    ASSERT_TRUE(icon->isVisible());
    QTest::mouseClick(const_cast<QLabel*>(icon), Qt::LeftButton);
    EXPECT_FALSE(popup->isVisible());
    auto* window = OpenAskWindow();
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(microphone.on);
    EXPECT_EQ(window->CurrentTopic(), QStringLiteral("extrudeButton"));

    microphone.Say(QStringLiteral("How do I use this?"));
    EXPECT_FALSE(microphone.on) << "one question at a time";
    EXPECT_EQ(window->CurrentTopic(), QStringLiteral("extrudeButton"));
    EXPECT_TRUE(window->findChild<QTextBrowser*>(QStringLiteral("askAnswer"))->toPlainText().contains(QStringLiteral("Taper")));

    window->Listen(true);
    microphone.Say(QStringLiteral("How do I round an edge?"));
    EXPECT_EQ(window->CurrentTopic(), QStringLiteral("filletButton"));
    EXPECT_EQ(OpenWindow(), nullptr);
    QTest::mouseClick(window->findChild<QPushButton*>(QStringLiteral("askOpen")), Qt::LeftButton);
    ASSERT_NE(OpenWindow(), nullptr);
    EXPECT_EQ(OpenWindow()->CurrentTopic(), QStringLiteral("filletButton"));

    window->Listen(true);
    window->close();
    EXPECT_FALSE(microphone.on) << "it listens unseen";
}

TEST_F(HelpTest, AskingForTheManualOpensIt) {
    FakeListener microphone;
    Rest(Button("extrudeButton"));
    popup->AskHere();
    microphone.Say(QStringLiteral("Open the manual."));
    ASSERT_NE(OpenWindow(), nullptr);
    EXPECT_EQ(OpenWindow()->CurrentTopic(), QStringLiteral("extrudeButton"));
    EXPECT_EQ(OpenAskWindow(), nullptr);

    Rest(Button("extrudeButton"));
    popup->AskHere();
    microphone.Say(QStringLiteral("Show me chamfer in the manual."));
    EXPECT_EQ(OpenWindow()->CurrentTopic(), QStringLiteral("chamferButton"));
}

TEST_F(HelpTest, QuestionsCanBeTypedWhenTheMicrophoneFails) {
    FakeListener microphone;
    microphone.problem = QStringLiteral("No microphone was found.");
    Rest(Button("extrudeButton"));
    popup->AskHere();
    auto* window = OpenAskWindow();
    ASSERT_NE(window, nullptr);
    EXPECT_FALSE(window->IsListening());
    EXPECT_EQ(window->findChild<QLabel*>(QStringLiteral("askMessage"))->text(), microphone.problem);
    auto* question = window->findChild<QLineEdit*>(QStringLiteral("askQuestion"));
    question->setText(QStringLiteral("how do I make a hole"));
    QTest::keyClick(question, Qt::Key_Return);
    EXPECT_EQ(window->CurrentTopic(), QStringLiteral("holeButton"));
    question->setText(QStringLiteral("bananas and elephants"));
    QTest::keyClick(question, Qt::Key_Return);
    EXPECT_TRUE(window->CurrentTopic().isEmpty());
    window->close();
}

TEST_F(HelpTest, PopupHasNoMicrophoneWhereTheProgramCannotListen) {
    { const FakeListener gone; }
    ASSERT_EQ(QuestionListener::Current(), nullptr);
    Rest(Button("extrudeButton"));
    EXPECT_TRUE(popup->findChild<QLabel*>(QStringLiteral("helpLink"))->isVisible());
    EXPECT_FALSE(popup->findChild<QLabel*>(QStringLiteral("helpAsk"))->isVisible());
}

TEST_F(HelpTest, PopupSaysWhyAButtonIsGrey) {
    Rest(Button("extrudeButton"));
    EXPECT_TRUE(popup->findChild<QLabel*>(QStringLiteral("helpNote"))->isHidden());
    Rest(Button("sketch.line"));
    const auto* note = popup->findChild<QLabel*>(QStringLiteral("helpNote"));
    EXPECT_TRUE(note->isVisibleTo(popup));
}

TEST_F(HelpTest, ButtonsOfThePdmWindowInTabletModeAreDescribed) {
    if (!Button("pdmConnectButton")) {
        GTEST_SKIP() << "built without PDM";
    }
    desktop.UseByTouch(true);
    Button("pdmConnectButton")->click();
    auto* window = desktop.findChild<QWidget*>(QStringLiteral("pdmTouchWindow"));
    ASSERT_NE(window, nullptr);
    auto* help = window->findChild<HelpPopup*>();
    ASSERT_NE(help, nullptr);
    FakeListener microphone;
    int buttons = 0;
    for (auto* button : window->findChildren<QToolButton*>()) {
        if (button->isVisible() && button->objectName().startsWith(QLatin1String("pdmTouch"))) {
            help->hide();
            Rest(button);
            EXPECT_TRUE(help->isVisible()) << button->objectName().toStdString();
            EXPECT_TRUE(help->findChild<QLabel*>(QStringLiteral("helpLink"))->isVisible());
            EXPECT_TRUE(help->findChild<QLabel*>(QStringLiteral("helpAsk"))->isVisible());
            ++buttons;
        }
    }
    EXPECT_EQ(buttons, 9);
    auto* more = window->findChild<QToolButton*>(QStringLiteral("pdmTouchMore"));
    int entries = 0;
    for (const auto* action : more->menu()->actions()) {
        if (!action->isSeparator()) {
            ExpectDescribed(action->objectName());
            ++entries;
        }
    }
    EXPECT_EQ(entries, 40);

    // A finger holds the button. The command does not run, and the pop-up stays when the finger is gone.
    auto* close = window->findChild<QToolButton*>(QStringLiteral("pdmTouchClose"));
    help->hide();
    QCursor::setPos(close->mapToGlobal(close->rect().center()));
    QTest::qWait(50); // The cursor's own movement comes first.
    QTest::mousePress(close, Qt::LeftButton);
    ASSERT_TRUE(QTest::qWaitFor([&]() { return help->isVisible(); }, 3000));
    QTest::mouseRelease(close, Qt::LeftButton);
    QCursor::setPos(window->mapToGlobal(QPoint(5, window->height() - 5)));
    QTest::qWait(1000);
    EXPECT_TRUE(window->isVisible()) << "the command ran";
    EXPECT_TRUE(help->isVisible());
    EXPECT_EQ(help->CurrentTopic(), QStringLiteral("pdmTouchClose"));

    // Holding More shows only the pop-up. A tap opens its menu.
    help->hide();
    QCursor::setPos(more->mapToGlobal(more->rect().center()));
    QTest::qWait(50);
    QTest::mousePress(more, Qt::LeftButton);
    ASSERT_TRUE(QTest::qWaitFor([&]() { return help->isVisible(); }, 3000));
    QTest::mouseRelease(more, Qt::LeftButton);
    QTest::qWait(100);
    EXPECT_FALSE(more->menu()->isVisible());
    EXPECT_EQ(help->CurrentTopic(), QStringLiteral("pdmTouchMore"));
    help->hide();
    QTimer::singleShot(500, more->menu(), &QMenu::close); // The menu waits until then.
    bool opened = false;
    QObject::connect(more->menu(), &QMenu::aboutToShow, more, [&]() { opened = true; });
    QTest::mouseClick(more, Qt::LeftButton);
    QTest::qWait(700);
    EXPECT_TRUE(opened);
    EXPECT_FALSE(help->isVisible());

    // The link says that the manual is on its way, and the texts are as large as those of the window.
    Rest(close);
    auto* link = help->findChild<QLabel*>(QStringLiteral("helpLink"));
    EXPECT_GE(QFontInfo(link->font()).pixelSize(), QFontInfo(window->font()).pixelSize());
    help->OpenManualHere();
    EXPECT_TRUE(link->text().contains(QStringLiteral("Opening"))) << link->text().toStdString();
    ASSERT_TRUE(QTest::qWaitFor([]() { return OpenWindow() != nullptr; }, 5000));
    EXPECT_EQ(OpenWindow()->CurrentTopic(), QStringLiteral("pdmTouchClose"));
    EXPECT_FALSE(help->isVisible());

    // A tap runs it.
    QTest::mouseClick(close, Qt::LeftButton);
    EXPECT_FALSE(help->isVisible());
    EXPECT_FALSE(window->isVisible());
    desktop.UseByTouch(false);
}

TEST_F(HelpTest, OtherWidgetsKeepTheirTooltip) {
    Rest(desktop.findChild<QTreeWidget*>(QStringLiteral("modelBrowser")));
    EXPECT_FALSE(popup->isVisible());
    QWidget stranger;
    stranger.setObjectName(QStringLiteral("extrudeButton"));
    Rest(&stranger);
    EXPECT_FALSE(popup->isVisible());
}

TEST_F(HelpTest, MenuEntriesHaveAPopupWithAWorkingLink) {
    auto* menu = Button("fileButton")->menu();
    menu->popup(QPoint(10, 60));
    auto* entry = menu->findChild<QAction*>(QStringLiteral("exportStlAction"));
    Rest(menu, menu->actionGeometry(entry).center());
    ASSERT_TRUE(popup->isVisible());
    EXPECT_EQ(popup->CurrentTopic(), QStringLiteral("exportStlButton"));
    EXPECT_FALSE(popup->geometry().intersects(menu->geometry()));
    // An open menu gets every click, also one beside it.
    auto* link = popup->findChild<QLabel*>(QStringLiteral("helpLink"));
    QTest::mouseClick(menu, Qt::LeftButton, {}, menu->mapFromGlobal(link->mapToGlobal(link->rect().center())));
    EXPECT_FALSE(menu->isVisible());
    ASSERT_NE(OpenWindow(), nullptr);
    EXPECT_EQ(OpenWindow()->CurrentTopic(), QStringLiteral("exportStlButton"));
}

TEST_F(HelpTest, F1OpensTheManualAtTheDescriptionOnShow) {
    desktop.activateWindow();
    Rest(Button("shellButton"));
    QTest::keyClick(&desktop, Qt::Key_F1);
    ASSERT_NE(OpenWindow(), nullptr);
    EXPECT_EQ(OpenWindow()->CurrentTopic(), QStringLiteral("shellButton"));
    Button("helpButton")->click();
    EXPECT_EQ(OpenWindow()->CurrentTopic(), QStringLiteral("start"));
}

TEST_F(HelpTest, ManualLeavesAnOpenCommandPanelAlone) {
    document::FeatureNode box;
    box.type = document::FeatureType::Box;
    box.parameters = {{"dx", 40.0}, {"dy", 40.0}, {"dz", 20.0}};
    ASSERT_TRUE(session.AddFeature(box).ok);
    desktop.RefreshFromDocument();
    bool sawPanel = false;
    QTimer::singleShot(0, &desktop, [&]() {
        for (auto* panel : desktop.findChildren<QDialog*>(QStringLiteral("commandPanel"))) {
            desktop.ExecuteRegistryCommand(QStringLiteral("help.manual"));
            sawPanel = panel->isVisibleTo(&desktop) && OpenWindow() != nullptr;
            panel->reject();
        }
    });
    Button("moveBodyButton")->click();
    EXPECT_TRUE(sawPanel);
}

/// The tablet workspace with the desktop behind it, drawn in software.
TEST(AboutTest, ShowsVersionDateAndLicense) {
    const auto& data = AboutData::Instance();
    EXPECT_TRUE(data.date.isValid());
    const QString before = QCoreApplication::applicationVersion();
    QCoreApplication::setApplicationVersion(QStringLiteral("12.34.5"));
    const QString text = AboutMarkdown();
    QCoreApplication::setApplicationVersion(before);
    EXPECT_TRUE(text.contains(QStringLiteral("12.34.5")));
    EXPECT_TRUE(text.contains(QLocale().toString(data.date, QLocale::LongFormat)));
    EXPECT_TRUE(text.contains(QStringLiteral("no warranty")));
    EXPECT_TRUE(LicenseText(QStringLiteral("SPARK3D")).contains(QStringLiteral("GNU GENERAL PUBLIC LICENSE")));
}

TEST(AboutTest, EverySoftwareHasALicenseAndAWebsite) {
    int rows = 0;
    for (const auto& line : AboutMarkdown().split(QLatin1Char('\n'))) {
        if (!line.startsWith(QLatin1Char('|')) || line.startsWith(QStringLiteral("| ---")) ||
            line.startsWith(QStringLiteral("| Software")) || line.startsWith(QStringLiteral("| Package")) ||
            line.startsWith(QStringLiteral("| Data")) || line.startsWith(QStringLiteral("| Design"))) {
            continue;
        }
        ++rows;
        const auto cells = line.split(QLatin1Char('|'), Qt::SkipEmptyParts);
        EXPECT_GE(cells.size(), 3) << line.toStdString();
        EXPECT_FALSE(cells.value(cells.size() - 2).trimmed().isEmpty()) << line.toStdString();
        EXPECT_TRUE(cells.last().contains(QStringLiteral("https://")) || cells.last().contains(QStringLiteral("http://")))
            << line.toStdString();
    }
    EXPECT_GT(rows, 15);
    for (const auto& package : AboutData::Instance().packages) {
        EXPECT_FALSE(LicenseText(package.name).isEmpty()) << package.name.toStdString();
        EXPECT_FALSE(package.license.isEmpty()) << "name the license of " << package.name.toStdString() << " in about_data.cmake";
    }
#ifdef SPARK3D_USES_VCPKG
    EXPECT_GT(AboutData::Instance().packages.size(), 50) << "the packages of vcpkg were not found";
#endif
}

// A new dependency must be added to THIRD_PARTY_NOTICES.md.
TEST(AboutTest, EveryPinnedDependencyIsListed) {
    const auto read = [](const char* name) {
        QFile file(QStringLiteral(SPARK3D_SOURCE_DIR "/") + QLatin1String(name));
        EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << name;
        return file.readAll();
    };
    QStringList names = QJsonDocument::fromJson(read("tools-manifest.json")).object()[QLatin1String("tools")].toObject().keys();
    for (const auto& value : QJsonDocument::fromJson(read("vcpkg.json")).object()[QLatin1String("dependencies")].toArray()) {
        names << (value.isString() ? value.toString() : value.toObject()[QLatin1String("name")].toString());
    }
    const QHash<QString, QString> shownAs{
        {QStringLiteral("opencascade"), QStringLiteral("open cascade technology")},
        {QStringLiteral("qtkeychain-qt6"), QStringLiteral("qtkeychain")},
        {QStringLiteral("nlohmann-json"), QStringLiteral("json for modern c++")},
        {QStringLiteral("gtest"), QStringLiteral("googletest")},
        {QStringLiteral("whisper-cpp"), QStringLiteral("whisper.cpp")},
    };
    const QString listed = AboutMarkdown().section(QStringLiteral("## All packages"), 0, 0).toLower();
    EXPECT_GT(names.size(), 15);
    for (const auto& name : names) {
        QString wanted = shownAs.value(name, name);
        if (wanted.startsWith(QStringLiteral("qt")) && wanted != QStringLiteral("qtkeychain")) {
            wanted = QStringLiteral("qt 6"); // Its modules come under one name.
        }
        EXPECT_TRUE(listed.contains(wanted)) << name.toStdString() << " is missing in THIRD_PARTY_NOTICES.md";
    }
}

TEST(AboutTest, WindowShowsALicenseAndReturns) {
    const auto* window = OpenAbout();
    ASSERT_NE(window, nullptr);
    const auto* logo = window->findChild<QLabel*>(QStringLiteral("aboutLogo"));
    ASSERT_NE(logo, nullptr);
    EXPECT_FALSE(logo->pixmap().isNull());
    auto* text = window->findChild<QTextBrowser*>(QStringLiteral("aboutText"));
    ASSERT_NE(text, nullptr);
    EXPECT_TRUE(text->toPlainText().contains(QStringLiteral("Open CASCADE")));
    QTest::qWait(50);
    EXPECT_EQ(text->verticalScrollBar()->value(), 0);
    Q_EMIT text->anchorClicked(QUrl(QStringLiteral("license:SPARK3D")));
    EXPECT_TRUE(text->toPlainText().contains(QStringLiteral("TERMS AND CONDITIONS")));
    Q_EMIT text->anchorClicked(QUrl(QStringLiteral("about:")));
    EXPECT_TRUE(text->toPlainText().contains(QStringLiteral("Open CASCADE")));
    delete window;
}

class TabletHelpTest : public HelpTest {
protected:
    TabletHelpTest() {
        tablet = std::make_unique<TabletWorkspace>(session);
        tablet->Bridge()->SetHost(&desktop);
        tablet->resize(1000, 750);
        tablet->show();
        overlay = tablet->findChild<QQuickWidget*>();
        QTest::qWait(50);
    }

    template <typename Visit>
    static void ForEachItem(QQuickItem* parent, const Visit& visit) {
        for (auto* child : parent->childItems()) {
            visit(child);
            ForEachItem(child, visit);
        }
    }

    QQuickItem* VisibleWith(const char* property, const QString& value) const {
        QQuickItem* found = nullptr;
        ForEachItem(overlay->rootObject(), [&](QQuickItem* item) {
            if (!found && item->isVisible() && item->property(property).toString() == value) {
                found = item;
            }
        });
        return found;
    }

    static QPoint CenterOf(const QQuickItem* item) {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    }

    /// Clicks go to the window of the Quick widget only through the widget.
    void Hold(const QString& helpId, int ms = 1000) {
        const auto* item = VisibleWith("helpId", helpId);
        ASSERT_NE(item, nullptr) << helpId.toStdString();
        QTest::mousePress(overlay, Qt::LeftButton, {}, CenterOf(item));
        QTest::qWait(ms);
        QTest::mouseRelease(overlay, Qt::LeftButton, {}, CenterOf(item));
        QTest::qWait(50);
    }

    /// QTest::mouseMove only moves the cursor, which another window may be covering.
    void MoveMouse(const QPoint& at) {
        QMouseEvent move(QEvent::MouseMove, at, overlay->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(overlay, &move);
    }

    std::unique_ptr<TabletWorkspace> tablet;
    QQuickWidget* overlay = nullptr;
};

TEST_F(TabletHelpTest, EveryTabletIconIsDescribed) {
    int checked = 0;
    const auto check = [&checked](const QVariantList& groups) {
        for (const auto& group : groups) {
            for (const auto& command : group.toMap().value(QStringLiteral("commands")).toList()) {
                ExpectDescribed(command.toMap().value(QStringLiteral("id")).toString());
                ++checked;
            }
        }
    };
    for (const char* menu : {"File", "Sketch", "Insert", "Construct", "Transform", "Tools", "More"}) {
        check(tablet->Bridge()->menu(QString::fromLatin1(menu)));
    }
    EXPECT_GT(checked, 50);

    // The other icons are written in QML, some of them in panels that are closed now.
    checked = 0;
    ForEachItem(overlay->rootObject(), [&checked](const QQuickItem* item) {
        if (const QString id = item->property("helpId").toString(); !id.isEmpty()) {
            ExpectDescribed(id);
            ++checked;
        }
    });
    EXPECT_GT(checked, 45);
    for (const char* id : {"file.new", "file.new_building", "tablet.building", "file.open", "file.save", "file.save_as", "file.export_step", "file.export_stl", "file.import", "file.export",
                           "edit.offset", "edit.extrude", "edit.shell", "edit.fillet", "edit.chamfer",
                           "edit.extrude_sketch", "edit.tilt_face", "edit.move_body", "edit.scale_body", "tablet.edit_sketch", "tablet.delete_face", "tablet.look_at",
                           "tablet.isolate", "tablet.hide", "tablet.render_done"}) {
        ExpectDescribed(QString::fromLatin1(id));
    }
}

TEST_F(TabletHelpTest, HoldingAnIconDescribesItWithoutRunningIt) {
    Hold(QStringLiteral("tablet.tools"));
    EXPECT_EQ(tablet->Bridge()->Help().value(QStringLiteral("id")).toString(), QStringLiteral("tablet.tools"));
    EXPECT_NE(VisibleWith("objectName", QStringLiteral("helpCard")), nullptr);
    EXPECT_TRUE(overlay->rootObject()->property("menu").toString().isEmpty()) << "the hold also opened the menu";

    QTest::mouseClick(overlay, Qt::LeftButton, {}, QPoint(500, 600));
    EXPECT_TRUE(tablet->Bridge()->Help().isEmpty());
}

TEST_F(TabletHelpTest, CardLinkOpensThatSection) {
    Hold(QStringLiteral("tablet.history"));
    const auto* card = VisibleWith("objectName", QStringLiteral("helpCard"));
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(QRectF(0, 0, 1000, 750).contains(card->mapRectToScene(card->boundingRect())));
    const auto* link = VisibleWith("objectName", QStringLiteral("helpLink"));
    ASSERT_NE(link, nullptr);
    QTest::mouseClick(overlay, Qt::LeftButton, {}, CenterOf(link));
    ASSERT_NE(OpenWindow(), nullptr);
    EXPECT_EQ(OpenWindow()->CurrentTopic(), QStringLiteral("tablet.history"));
}

TEST_F(TabletHelpTest, CardListensToAQuestion) {
    FakeListener microphone;
    Hold(QStringLiteral("tablet.history"));
    const auto* ask = VisibleWith("objectName", QStringLiteral("helpAsk"));
    ASSERT_NE(ask, nullptr);
    QTest::mouseClick(overlay, Qt::LeftButton, {}, CenterOf(ask));
    auto* window = OpenAskWindow();
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(microphone.on);
    EXPECT_EQ(window->CurrentTopic(), QStringLiteral("tablet.history"));
    window->close();
    EXPECT_FALSE(microphone.on);
}

TEST_F(TabletHelpTest, GreyIconsAreDescribedButDoNotRun) {
    ASSERT_FALSE(tablet->Bridge()->CanUndo());
    Hold(QStringLiteral("edit.undo"));
    EXPECT_EQ(tablet->Bridge()->Help().value(QStringLiteral("id")).toString(), QStringLiteral("undoButton"));
}

TEST_F(TabletHelpTest, CardDoesNotCoverTheMenuOfAClickedIcon) {
    const auto* item = VisibleWith("helpId", QStringLiteral("tablet.add"));
    ASSERT_NE(item, nullptr);
    MoveMouse(QPoint(500, 600));
    MoveMouse(CenterOf(item));
    QTest::mouseClick(overlay, Qt::LeftButton, {}, CenterOf(item));
    QTest::qWait(1000);
    EXPECT_TRUE(tablet->Bridge()->Help().isEmpty());
}

TEST_F(TabletHelpTest, AnIconThatScrollsBelowTheLastTouchOpensNoCard) {
    // Qt tells an icon that a mouse is over it when it comes to where the finger was.
    const auto* item = VisibleWith("helpId", QStringLiteral("tablet.add"));
    ASSERT_NE(item, nullptr);
    auto* screen = QTest::createTouchDevice();
    const QPoint beside = overlay->mapTo(tablet.get(), QPoint(500, 600));
    QTest::touchEvent(tablet->windowHandle(), screen).press(0, beside);
    QTest::touchEvent(tablet->windowHandle(), screen).release(0, beside);
    const QPoint at = CenterOf(item);
    QMouseEvent made(QEvent::MouseMove, at, at, overlay->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier, Qt::MouseEventSynthesizedByQt);
    QApplication::sendEvent(overlay, &made);
    QTest::qWait(1000);
    EXPECT_TRUE(tablet->Bridge()->Help().isEmpty());

    // A mouse that is used afterwards still gets its card.
    MoveMouse(QPoint(500, 600));
    MoveMouse(at);
    QTest::qWait(1000);
    EXPECT_FALSE(tablet->Bridge()->Help().isEmpty());
}

TEST_F(TabletHelpTest, RestingMouseShowsTheCardUntilItLeaves) {
    const auto* item = VisibleWith("helpId", QStringLiteral("tablet.add"));
    ASSERT_NE(item, nullptr);
    MoveMouse(QPoint(500, 600));
    MoveMouse(CenterOf(item));
    QTest::qWait(1000);
    EXPECT_EQ(tablet->Bridge()->Help().value(QStringLiteral("id")).toString(), QStringLiteral("tablet.add"));
    const auto* link = VisibleWith("objectName", QStringLiteral("helpLink"));
    ASSERT_NE(link, nullptr);
    MoveMouse(CenterOf(link));
    QTest::qWait(700);
    EXPECT_FALSE(tablet->Bridge()->Help().isEmpty()) << "it closed before the link could be clicked";
    MoveMouse(QPoint(800, 650));
    QTest::qWait(700);
    EXPECT_TRUE(tablet->Bridge()->Help().isEmpty());
}

} // namespace

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    if (GTEST_FLAG_GET(list_tests)) {
        return RUN_ALL_TESTS();
    }
    qputenv("QT_QPA_PLATFORM", "offscreen");
#if defined(Q_OS_WIN)
    // Without this folder the offscreen platform has no fonts there. It draws wide boxes instead, and
    // the ribbon folds panels whose buttons the tests need.
    if (!qEnvironmentVariableIsSet("QT_QPA_FONTDIR")) {
        qputenv("QT_QPA_FONTDIR", qgetenv("WINDIR") + "/Fonts");
    }
#endif
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    const QTemporaryDir settings; // The tests must not touch the settings of the person who runs them.
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    return RUN_ALL_TESTS();
}

#include "help_tests.moc"
