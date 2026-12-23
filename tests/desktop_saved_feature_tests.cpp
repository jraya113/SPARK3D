// Save Feature and Insert Feature.
#include "desktop_test_fixture.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/saved_feature.hpp"

#include <QLineEdit>
#include <QListWidget>

namespace {

class DesktopSavedFeatureTest : public DesktopWorkspaceTest {
protected:
    /// Hands the next command panel to `use`, also when a file dialog comes first.
    void WhenPanelOpens(const std::function<void(QDialog&)>& use) {
        auto* timer = new QTimer(&workspace);
        QObject::connect(timer, &QTimer::timeout, &workspace, [this, timer, use]() {
            if (auto* panel = OpenPanel()) {
                timer->stop();
                timer->deleteLater();
                use(*panel);
            }
        });
        timer->start(5);
    }
    void WhenFileDialogOpens(const QString& path) {
        auto* timer = new QTimer(&workspace);
        QObject::connect(timer, &QTimer::timeout, &workspace, [timer, path]() {
            if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                timer->stop();
                timer->deleteLater();
                dialog->selectFile(path);
                static_cast<QDialog*>(dialog)->accept();
            }
        });
        timer->start(5);
    }
    static void Tick(QListWidget& list, const QString& text) {
        const auto found = list.findItems(text, Qt::MatchExactly);
        ASSERT_EQ(found.size(), 1) << text.toStdString();
        found.front()->setCheckState(Qt::Checked);
    }
    static void Ok(QDialog& panel) { panel.findChild<QPushButton*>(QStringLiteral("okButton"))->click(); }
    static QString Message(QDialog& panel) { return panel.findChild<QLabel*>(QStringLiteral("panelMessage"))->text(); }

    const QString file = folder.filePath(QStringLiteral("Pocket.spark3d"));
};

} // namespace

TEST_F(DesktopSavedFeatureTest, APocketIsKeptAndPutIntoAnotherPart) {
    const auto body = AddBox(40, 40, 10);
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.name = "Sketch1";
    sketch.targetBodyId = body;
    sketch.targetFaceId = Face(body, up);
    auto data = std::make_shared<spark3d::document::SketchData>();
    data->points = {{1, {12, 12}}};
    spark3d::document::SketchCurve circle;
    circle.id = 2;
    circle.kind = spark3d::kernel::SketchCurveKind::Circle;
    circle.points = {1};
    circle.radius = 5.0;
    data->curves = {circle};
    data->nextId = 3;
    sketch.sketch = data;
    ASSERT_TRUE(session.AddFeature(sketch).ok);
    FeatureNode cut;
    cut.type = FeatureType::ExtrudeSketch;
    cut.name = "Pocket1";
    cut.referenceFeatureId = session.ListFeatures().back().id;
    cut.targetBodyId = body;
    cut.booleanOp = spark3d::kernel::BooleanOp::Cut;
    cut.parameters = {{"distance", 4.0}, {"side", 1.0}};
    const auto added = session.AddFeature(cut);
    ASSERT_TRUE(added.ok) << added.error;
    workspace.RefreshFromDocument();
    const double pocket = 16000.0 - session.GetBodyVolume(body).value;
    ASSERT_GT(pocket, 300.0);

    WhenPanelOpens([&](QDialog& panel) {
        auto* features = panel.findChild<QListWidget*>(QStringLiteral("features"));
        auto* sizes = panel.findChild<QListWidget*>(QStringLiteral("sizes"));
        Ok(panel);
        EXPECT_FALSE(Message(panel).isEmpty()) << "nothing is chosen";
        Tick(*features, QStringLiteral("Pocket1"));
        Tick(*sizes, QStringLiteral("Pocket1Distance"));
        sizes->findItems(QStringLiteral("Pocket1Distance"), Qt::MatchExactly).front()->setText(QStringLiteral("Deep"));
        Ok(panel);
        EXPECT_TRUE(Message(panel).contains(QStringLiteral("name"))) << Message(panel).toStdString();
        panel.findChild<QLineEdit*>(QStringLiteral("featureName"))->setText(QStringLiteral("Pocket"));
        WhenFileDialogOpens(file);
        Ok(panel);
    });
    Click(QStringLiteral("saveFeatureButton"));
    ASSERT_TRUE(QFile::exists(file)) << Error() << status;
    EXPECT_TRUE(session.ListGlobalParameters().empty()) << "this part stays as it is";

    Run("file.new");
    const auto other = AddBox(80, 60, 30);
    WhenFileDialogOpens(file);
    WhenPanelOpens([&](QDialog& panel) {
        Ok(panel);
        EXPECT_NE(OpenPanel(), nullptr) << "a face is missing";
        Select(Face(other, {1, 0, 0}));
        panel.findChild<QLineEdit*>(QStringLiteral("size_Deep"))->setText(QStringLiteral("4 +"));
        Ok(panel);
        EXPECT_FALSE(Message(panel).isEmpty()) << "the formula is wrong";
        panel.findChild<QLineEdit*>(QStringLiteral("size_Deep"))->setText(QStringLiteral("8"));
        Ok(panel);
    });
    Click(QStringLiteral("insertFeatureButton"));
    EXPECT_NEAR(80.0 * 60.0 * 30.0 - session.GetBodyVolume(other).value, 2.0 * pocket, 1e-3) << Error();
    ASSERT_NE(Row("Pocket"), nullptr) << "the folder in the browser";
    Run("edit.undo");
    EXPECT_EQ(session.ListFeatures().size(), 1u);
}

TEST_F(DesktopSavedFeatureTest, AnOrdinaryPartIsNoSavedFeature) {
    AddBox(10, 10, 10);
    const QString part = folder.filePath(QStringLiteral("part.spark3d"));
    PickFile(part);
    Run("file.save_as");
    WhenFileDialogOpens(part);
    Click(QStringLiteral("insertFeatureButton"));
    EXPECT_NE(Error().find("no saved feature"), std::string::npos) << Error();
}
