// Copy Design, and other names for parts that assemblies use, in the Spark Vault tab.
#include "desktop_pdm_fixture.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/services/pdm/workspace.hpp"

#include <nlohmann/json.hpp>

namespace {

namespace package = spark3d::package;

class DesktopPdmNamesTest : public DesktopPdmTest {
protected:
    /// Puts a model of these parts into the vault, as another computer does.
    void Put(const std::string& path, const std::vector<std::string>& uses = {}) {
        nlohmann::json features = nlohmann::json::array();
        for (const auto& use : uses) {
            features.push_back({{"type", "Component"}, {"component", use}});
        }
        const auto file = PathIn("made") / path;
        std::filesystem::create_directories(file.parent_path());
        const nlohmann::json model{{"version", 3}, {"features", features}, {"properties", nlohmann::json::object()}, {"bodies", path}};
        ASSERT_EQ(package::SaveAt(file, uses.empty() ? package::Kind::Part : package::Kind::Assembly, {{"document.json", model.dump(), 3}}), "");
        pdm::CommitItem item;
        item.path = path;
        for (const auto& use : uses) {
            item.uses.push_back(path.substr(0, path.rfind('/') + 1) + use);
        }
        item.properties = pdm::ReadFacts(file).properties;
        QFile bytes(QString::fromStdU16String(file.u16string()));
        ASSERT_TRUE(bytes.open(QIODevice::ReadOnly));
        item.content = QCryptographicHash::hash(bytes.readAll(), QCryptographicHash::Sha256).toHex().toStdString();
        std::filesystem::copy_file(file, vault->IncomingFolder() / "upload", std::filesystem::copy_options::overwrite_existing);
        vault->AcceptContent(vault->IncomingFolder() / "upload", item.content);
        static_cast<void>(vault->CommitFiles({"ada", pdm::Role::Administrator}, {{item}, {}, false, "PC"}));
    }
    std::filesystem::path Here(const char* path) { return std::filesystem::path(Page().Root().toStdU16String()) / path; }
    std::vector<std::string> UsesHere(const char* path) { return pdm::ReadFacts(Here(path)).uses; }
};

TEST_F(DesktopPdmNamesTest, ADesignIsCopiedAndAPartRenamed) {
    Put("parts/bolt.SPARK");
    Put("parts/shaft.SPARK");
    Put("pump.SPARK", {"parts/bolt.SPARK", "parts/shaft.SPARK"});
    Connect();
    SelectFile(QStringLiteral("pump.SPARK"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmDesignCopyDialog"));
        auto* files = dialog.findChild<QTableWidget*>(QStringLiteral("pdmDesignFiles"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return files->rowCount() == 3; }, 20000));
        EXPECT_EQ(dialog.findChild<QLineEdit*>(QStringLiteral("pdmDesignFolder"))->text(), QStringLiteral("pump copy"));
        Type(dialog, "pdmDesignFolder", QStringLiteral("Mixer"));
        Type(dialog, "pdmDesignFind", QStringLiteral("pump"));
        Type(dialog, "pdmDesignReplace", QStringLiteral("mixer"));
        EXPECT_EQ(files->item(0, 1)->text(), QStringLiteral("Mixer/mixer.SPARK"));
        const auto rowOf = [&](const char* path) { return files->findItems(QString::fromLatin1(path), Qt::MatchExactly).front()->row(); };
        files->item(rowOf("parts/bolt.SPARK"), 0)->setCheckState(Qt::Unchecked);
        QCoreApplication::processEvents();
        files->item(rowOf("parts/shaft.SPARK"), 1)->setText(QStringLiteral("Mixer/parts/axle.SPARK"));
        QCoreApplication::processEvents();
        EXPECT_EQ(files->item(rowOf("parts/bolt.SPARK"), 1)->text(), QStringLiteral("Uses the same file"));
        EXPECT_EQ(files->item(rowOf("parts/shaft.SPARK"), 1)->text(), QStringLiteral("Mixer/parts/axle.SPARK"));
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QStringLiteral("/pdm-copy-design.png"));
        }
        const QPointer<QDialog> open = &dialog;
        dialog.findChild<QPushButton*>(QStringLiteral("pdmDesignCopyButton"))->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return !open || !open->isVisible() || files->isEnabled(); }, 20000));
        EXPECT_TRUE(!open || !open->isVisible()) << open->findChild<QLabel*>(QStringLiteral("pdmDesignState"))->text().toStdString();
    });
    Click("pdmCopyDesignButton");
    Settle();
    EXPECT_EQ(vault->FilesAt({"Mixer/mixer.SPARK", "Mixer/parts/axle.SPARK", "Mixer/parts/bolt.SPARK"}).size(), 2U);
    EXPECT_EQ(UsesHere("Mixer/mixer.SPARK"), (std::vector<std::string>{"../parts/bolt.SPARK", "parts/axle.SPARK"}));
    SelectFile(QStringLiteral("mixer.SPARK")); // Its folder is open now.
    NextText(QStringLiteral("blender.SPARK"));
    Click("pdmRenameButton");
    Settle();
    EXPECT_TRUE(std::filesystem::exists(Here("Mixer/blender.SPARK")));

    const auto bolt = vault->FilesAt({"parts/bolt.SPARK"}).at(0);
    vault->RenameFile({"ada", pdm::Role::Administrator}, bolt.id, "screw.SPARK");
    SelectFile(QStringLiteral("blender.SPARK"));
    Click("pdmGetLatestButton");
    Settle();
    EXPECT_EQ(UsesHere("Mixer/blender.SPARK"), (std::vector<std::string>{"../parts/screw.SPARK", "parts/axle.SPARK"}));
}

} // namespace
