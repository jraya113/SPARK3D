// The work instructions of an assembly in the Spark Vault tab
#include "desktop_pdm_fixture.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QTabWidget>

namespace {

class DesktopPdmInstructionsTest : public DesktopPdmTest {
protected:
    /// An instruction for box.SPARK, as Workspace::Add stores it
    void PutInstruction(const std::string& path, const std::string& madeFrom) {
        const std::string content = QCryptographicHash::hash(QByteArray::fromStdString(path), QCryptographicHash::Sha256).toHex().toStdString();
        QFile file(QString::fromStdU16String((vault->IncomingFolder() / "upload").u16string()));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(QByteArray::fromStdString(path));
        file.close();
        vault->AcceptContent(vault->IncomingFolder() / "upload", content);
        pdm::CommitItem item;
        item.path = path;
        item.content = content;
        item.uses = {"box.SPARK"};
        item.counts = {{"box.SPARK", 0}};
        item.properties = {{pdm::kMadeFromProperty, madeFrom}};
        static_cast<void>(vault->CommitFiles({"ada", pdm::Role::Administrator}, {{item}, {}, false, "PC"}));
    }
    bool IsTabThere() {
        auto* tabs = workspace.findChild<QTabWidget*>(QStringLiteral("pdmDetails"));
        return tabs->isTabVisible(tabs->indexOf(Table("pdmInstructions")));
    }
};

TEST_F(DesktopPdmInstructionsTest, AreListedWithTheirModel) {
    Connect();
    AddPart(QStringLiteral("box.SPARK"), true);
    SelectFile(QStringLiteral("box.SPARK"));
    EXPECT_FALSE(IsTabThere());
    PutInstruction("Steps/box.winst", "1");
    Edit();
    NextCheckIn(QStringLiteral("Second"), false);
    Click("pdmCheckInButton");
    Settle();
    PutInstruction("new box.winst", "2");
    Click("pdmRefreshButton");
    Settle();
    EXPECT_EQ(Text("pdmTable", Table()->findItems(QStringLiteral("new box.winst"), Qt::MatchExactly).front()->row(), 1), "Work Instruction");
    SelectFile(QStringLiteral("box.SPARK"));
    ASSERT_TRUE(IsTabThere());
    const auto* table = Table("pdmInstructions");
    ASSERT_EQ(table->rowCount(), 2);
    const int old = table->findItems(QStringLiteral("Steps/box.winst"), Qt::MatchExactly).front()->row();
    EXPECT_EQ(Text("pdmInstructions", old, 1), "1, the latest is 2");
    EXPECT_EQ(Text("pdmInstructions", 1 - old, 1), "2");
    EXPECT_TRUE(table->item(old, 1)->font().bold());
    EXPECT_FALSE(table->item(1 - old, 1)->font().bold());
    if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
        workspace.findChild<QTabWidget*>(QStringLiteral("pdmDetails"))->setCurrentWidget(Table("pdmInstructions"));
        Page().grab().save(pictures + QStringLiteral("/pdm-instructions.png"));
    }
    SelectFile(QStringLiteral("new box.winst"));
    EXPECT_FALSE(IsTabThere());
}

} // namespace
