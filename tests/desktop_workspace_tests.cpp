#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QToolButton>

namespace {

TEST(DesktopWorkspaceTest, StressFieldIsDisabledWhileThereAreNoSolverResults) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    int argc = 1;
    char name[] = "spark3d_desktop_workspace_tests";
    char* argv[] = {name, nullptr};
    QApplication app(argc, argv);

    spark3d::document::DocumentSession session;
    spark3d::ui::desktop::DesktopWorkspace workspace(session);

    const auto* button = workspace.findChild<QToolButton*>(QStringLiteral("stressFieldButton"));
    ASSERT_NE(button, nullptr);
    EXPECT_FALSE(button->isEnabled());
    EXPECT_FALSE(button->toolTip().isEmpty());
}

} // namespace
