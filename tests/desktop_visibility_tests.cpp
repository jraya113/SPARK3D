// Hiding bodies, and a color for each part
#include "desktop_test_fixture.hpp"

#include <QTreeWidgetItemIterator>

namespace {

class DesktopVisibilityTest : public DesktopWorkspaceTest {
protected:
    std::vector<std::string> Hidden() const {
        return {workspace.HiddenBodies().begin(), workspace.HiddenBodies().end()};
    }

    QTreeWidgetItem* Row(const std::string& body) {
        auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            if ((*it)->data(0, Qt::UserRole).toString().toStdString() == body) {
                return *it;
            }
        }
        return nullptr;
    }

    bool IsGrey(const std::string& body) {
        auto* row = Row(body);
        return row != nullptr && row->data(0, Qt::ForegroundRole).isValid();
    }

    void SelectBody(const std::string& body) {
        auto* row = Row(body);
        ASSERT_NE(row, nullptr);
        emit row->treeWidget()->itemClicked(row, 0);
    }
};

} // namespace

TEST_F(DesktopVisibilityTest, HidesTheSelectionAndBringsItBack) {
    const auto first = AddBox(10, 10, 10);
    const auto second = AddBox(5, 5, 5, {50, 0, 0});
    workspace.MarkSaved();
    Run("view.hide");
    EXPECT_NE(Error().find("Select a body"), std::string::npos) << Error();
    SelectBody(first);
    Run("view.hide");
    EXPECT_EQ(Hidden(), std::vector<std::string>{first});
    EXPECT_TRUE(IsGrey(first));
    EXPECT_FALSE(IsGrey(second));
    EXPECT_FALSE(workspace.IsModified()) << "it is only a view";
    AddBox(2, 2, 2, {90, 0, 0});
    EXPECT_EQ(Hidden(), std::vector<std::string>{first}); // Also after a change of the model
    EXPECT_TRUE(IsGrey(first));
    Run("view.show_all");
    EXPECT_TRUE(Hidden().empty());
    EXPECT_FALSE(IsGrey(first));
}

TEST_F(DesktopVisibilityTest, IsolateKeepsOnlyTheSelection) {
    const auto first = AddBox(10, 10, 10);
    const auto second = AddBox(5, 5, 5, {50, 0, 0});
    const auto third = AddBox(2, 2, 2, {90, 0, 0});
    SelectBody(second);
    Run("view.isolate");
    EXPECT_EQ(Hidden(), (std::vector<std::string>{first, third}));
    Run("file.new"); // Every document has its own
    EXPECT_TRUE(Hidden().empty());
    workspace.findChild<QToolButton*>(QStringLiteral("otherDocumentTab"))->click();
    EXPECT_EQ(Hidden(), (std::vector<std::string>{first, third}));
}

TEST_F(DesktopVisibilityTest, EveryPartGetsAColor) {
    const auto& looks = workspace.BodyLooks();
    AddBox(10, 10, 10);
    AddBox(5, 5, 5, {50, 0, 0});
    Run("view.part_colors");
    ASSERT_EQ(looks.size(), 2u);
    ASSERT_TRUE(looks[0].color && looks[1].color);
    EXPECT_NE(looks[0].color, looks[1].color);
    EXPECT_TRUE(workspace.findChild<QToolButton*>(QStringLiteral("partColorsButton"))->isChecked());
    const auto before = looks[0].color;
    AddBox(2, 2, 2, {90, 0, 0});
    ASSERT_EQ(looks.size(), 3u); // A new part gets one too, and the others keep theirs.
    EXPECT_EQ(looks[0].color, before);
    Run("view.part_colors");
    EXPECT_TRUE(looks.empty());
    EXPECT_FALSE(workspace.findChild<QToolButton*>(QStringLiteral("partColorsButton"))->isChecked());
}
