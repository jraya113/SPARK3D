// The parts list, Where Used and Part Versions of the PDM tab.
#include "desktop_pdm_fixture.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QScrollBar>
#include <QTabWidget>
#include <QTreeWidget>

#include <algorithm>
#include <map>
#include <string>

namespace {

class DesktopPdmStructureTest : public DesktopPdmTest {
protected:
    /// Checks a file in as someone else, with how often it holds others.
    pdm::Id Store(const std::string& path, const std::map<std::string, int>& counts, pdm::Id file = 0, bool isCounted = true) {
        const QByteArray text = QByteArray::fromStdString(path + std::to_string(++number));
        const std::string hash = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex().toStdString();
        const auto upload = vault->IncomingFolder() / ("structure" + std::to_string(number));
        QFile out(QString::fromStdU16String(upload.u16string()));
        EXPECT_TRUE(out.open(QIODevice::WriteOnly) && out.write(text) == text.size());
        out.close();
        vault->AcceptContent(upload, hash);
        pdm::CommitItem item;
        item.file = file;
        item.path = path;
        item.content = hash;
        item.isCounted = isCounted;
        if (isCounted) {
            item.counts = counts;
        }
        for (const auto& [part, count] : counts) {
            item.uses.push_back(part);
        }
        if (file == 0) {
            if (isCounted && !counts.empty()) {
                item.standardParts = {{"library:iso-4017?size=M8&length=30", 4}};
            }
            return vault->CommitFiles(ben, {{item}, "First", false, "elsewhere"}).front();
        }
        item.baseVersion = vault->Files({file}).front().version;
        vault->CheckOut(ben, {file}, "elsewhere");
        vault->CommitFiles(ben, {{item}, "Changed", false, "elsewhere"});
        return file;
    }
    static QTreeWidgetItem* Line(QTreeWidget* tree, const QString& name) {
        const auto found = tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
        return found.isEmpty() ? nullptr : found.front();
    }
    /// Opens the list of a command and hands it to `use` once it is filled.
    void See(const char* button, const std::function<void(QTreeWidget&, QTreeWidget&, QDialog&)>& use) {
        Next<QDialog>([&](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmStructureDialog"));
            auto* levels = dialog.findChild<QTreeWidget*>(QStringLiteral("pdmStructureLevels"));
            auto* list = dialog.findChild<QTreeWidget*>(QStringLiteral("pdmStructureList"));
            ASSERT_TRUE(QTest::qWaitFor([&]() { return levels->topLevelItemCount() == 1; }, 20000));
            use(*levels, *list, dialog);
            dialog.reject();
        });
        Give(button);
        Settle();
    }
    /// The command from the ribbon, or from the window for tablets once that is open.
    void Give(const char* button) {
        if (!touch) {
            Click(button);
            return;
        }
        auto* action = touch->findChild<QAction*>(QString::fromLatin1(button));
        ASSERT_TRUE(action && action->isEnabled()) << button;
        action->trigger();
    }

    QWidget* touch = nullptr;
    pdm::Vault::User ben{"ben", pdm::Role::Editor};
    int number = 0;
};

TEST_F(DesktopPdmStructureTest, ListsPartsAndUsesAtAllLevels) {
    Store("wheel.SPARK", {});
    Store("axle.SPARK", {{"wheel.SPARK", 2}});
    Store("car.SPARK", {{"axle.SPARK", 2}, {"wheel.SPARK", 1}});
    Connect();

    SelectFile(QStringLiteral("car.SPARK"));
    See("pdmPartsListButton", [&](QTreeWidget& levels, QTreeWidget& list, QDialog& dialog) {
        const auto* wheel = Line(&list, QStringLiteral("wheel.SPARK"));
        ASSERT_TRUE(wheel);
        EXPECT_EQ(wheel->text(1), QStringLiteral("5"));
        EXPECT_EQ(list.topLevelItemCount(), 3) << "axle, wheel and screw";
        const auto* screw = Line(&list, QStringLiteral("Hex head screw ISO 4017 M8 x 30"));
        ASSERT_TRUE(screw);
        EXPECT_EQ(screw->text(1), QStringLiteral("12"));
        auto* axle = Line(&levels, QStringLiteral("axle.SPARK"));
        ASSERT_TRUE(axle);
        EXPECT_EQ(axle->text(1), QStringLiteral("2"));
        axle->setExpanded(true);
        EXPECT_EQ(axle->childCount(), 2);
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QStringLiteral("/pdm-parts-list.png"));
        }
        const QString table = folder.filePath(QStringLiteral("parts.csv"));
        PickFile(table);
        dialog.findChild<QPushButton*>(QStringLiteral("pdmStructureExport"))->click();
        QFile csv(table);
        ASSERT_TRUE(csv.open(QIODevice::ReadOnly));
        EXPECT_TRUE(csv.readAll().contains("\"wheel.SPARK\",\"5\""));
    });

    SelectFile(QStringLiteral("wheel.SPARK"));
    EXPECT_FALSE(Button("pdmPartsListButton")->isEnabled());
    EXPECT_FALSE(Button("pdmPartVersionsButton")->isEnabled());
    See("pdmWhereUsedButton", [&](QTreeWidget& levels, QTreeWidget& list, QDialog&) {
        EXPECT_EQ(levels.topLevelItem(0)->childCount(), 2);
        EXPECT_TRUE(Line(&levels, QStringLiteral("car.SPARK"))->font(0).bold());
        EXPECT_FALSE(Line(&levels, QStringLiteral("axle.SPARK"))->font(0).bold());
        ASSERT_EQ(list.topLevelItemCount(), 2);
        const auto* car = Line(&list, QStringLiteral("car.SPARK"));
        ASSERT_TRUE(car);
        EXPECT_EQ(car->text(1), QStringLiteral("5"));
        EXPECT_TRUE(car->font(0).bold());
        EXPECT_FALSE(Line(&list, QStringLiteral("axle.SPARK"))->font(0).bold());
    });
}

TEST_F(DesktopPdmStructureTest, WhereUsedExplainsAQuestionMark) {
    Store("wheel.SPARK", {});
    Store("axle.SPARK", {{"wheel.SPARK", 2}});
    Connect();
    const auto see = [&](const QString& quantity, bool isExplained) {
        SelectFile(QStringLiteral("wheel.SPARK"));
        See("pdmWhereUsedButton", [&](QTreeWidget&, QTreeWidget& list, QDialog& dialog) {
            const auto* line = Line(&list, QStringLiteral("axle.SPARK"));
            const auto* old = Line(&list, QStringLiteral("old.SPARK"));
            ASSERT_TRUE(line);
            EXPECT_EQ((old ? old : line)->text(1), quantity);
            const auto* state = dialog.findChild<QLabel*>(QStringLiteral("pdmStructureState"));
            EXPECT_EQ(state->text().contains(QStringLiteral("question mark")), isExplained) << state->text().toStdString();
        });
    };
    see(QStringLiteral("2"), false);
    Store("old.SPARK", {{"wheel.SPARK", 1}}, 0, false); // As an older version of SPARK3D checked it in
    see(QStringLiteral("?"), true);
}

TEST_F(DesktopPdmStructureTest, ButtonsAndHeadingsAreWholeInLargeLetters) {
    Store("wheel.SPARK", {});
    Connect();
    SelectFile(QStringLiteral("wheel.SPARK"));
    const QFont before = QApplication::font();
    QFont large = before;
    large.setPixelSize(17);
    QApplication::setFont(large);
    for (const char* command : {"pdmBranchesButton", "pdmOrdersButton"}) {
        Next<QDialog>([&](QDialog& dialog) {
            auto* table = dialog.findChildren<QTableWidget*>().front();
            ASSERT_TRUE(QTest::qWaitFor([&]() { return table->isEnabled(); }, 20000));
            for (const auto* button : dialog.findChildren<QPushButton*>()) {
                if (button->isVisible()) { // A page that was never open has no layout yet.
                    EXPECT_GE(button->width(), button->sizeHint().width()) << button->text().toStdString();
                }
            }
            if (auto* files = dialog.findChild<QTableWidget*>(QStringLiteral("pdmBranchFiles"))) {
                const auto* first = dialog.findChild<QPushButton*>(QStringLiteral("pdmBranchStart"));
                EXPECT_LT(files->geometry().bottom(), first->geometry().top()) << "the buttons lie on the list";
            }
            for (const auto* text : dialog.findChildren<QLabel*>()) {
                if (text->isVisible() && !text->text().isEmpty()) {
                    EXPECT_GE(text->height(), text->heightForWidth(text->width())) << text->text().toStdString();
                }
            }
            for (const auto* list : dialog.findChildren<QTableWidget*>()) {
                for (int i = 0; i < list->columnCount(); ++i) {
                    if (list->horizontalHeader()->sectionResizeMode(i) == QHeaderView::Interactive) {
                        EXPECT_GE(list->columnWidth(i), list->horizontalHeader()->sectionSizeHint(i)) << list->objectName().toStdString() << ' ' << i;
                    }
                }
            }
            if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
                dialog.grab().save(pictures + QStringLiteral("/large-") + dialog.objectName() + QStringLiteral(".png"));
            }
            dialog.reject();
        });
        Click(command);
        Settle();
    }
    QApplication::setFont(before);
}

TEST_F(DesktopPdmStructureTest, AnAssemblyKeepsTheVersionThatWasChosen) {
    const auto wheel = Store("wheel.SPARK", {});
    Store("axle.SPARK", {{"wheel.SPARK", 2}});
    Connect();
    SelectFile(QStringLiteral("axle.SPARK"));
    EXPECT_EQ(Text("pdmUses", 0, 5), "2");
    EXPECT_EQ(Text("pdmUses", 0, 6), "Newest");
    const auto choose = [&](const QString& choice) {
        Next<QDialog>([choice](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmPartVersionsDialog"));
            auto* takes = dialog.findChild<QComboBox*>();
            ASSERT_GE(takes->findText(choice), 0);
            takes->setCurrentIndex(takes->findText(choice));
            dialog.accept();
        });
        Click("pdmPartVersionsButton");
        Settle();
        SelectFile(QStringLiteral("axle.SPARK"));
    };
    choose(QStringLiteral("Always version 1"));
    EXPECT_EQ(Text("pdmUses", 0, 6), "Always version 1");
    Store("wheel.SPARK", {}, wheel);
    Click("pdmRefreshButton");
    Settle();
    SelectFile(QStringLiteral("axle.SPARK"));
    EXPECT_EQ(Text("pdmUses", 0, 1), "1");
    EXPECT_EQ(Text("pdmUses", 0, 2), "2");

    choose(QStringLiteral("Newest released"));
    EXPECT_NE(Error().find("no released version"), std::string::npos) << Error();
    EXPECT_EQ(Text("pdmUses", 0, 6), "Always version 1");
    choose(QStringLiteral("Newest"));
    EXPECT_EQ(Text("pdmUses", 0, 1), "2");
}

TEST_F(DesktopPdmStructureTest, AReleaseFixesTheParts) {
    Store("wheel.SPARK", {});
    Store("axle.SPARK", {{"wheel.SPARK", 2}});
    Connect();
    for (const char* file : {"wheel.SPARK", "axle.SPARK"}) {
        SelectFile(QString::fromLatin1(file));
        NextText(QStringLiteral("Checked"));
        Click("pdmReleaseButton");
        Settle();
    }
    SelectFile(QStringLiteral("axle.SPARK"));
    EXPECT_EQ(Text("pdmUses", 0, 6), "Fixed by the release") << Error();
    EXPECT_FALSE(Button("pdmPartVersionsButton")->isEnabled());
}

TEST_F(DesktopPdmStructureTest, AChangeOrderReleasesFiles) {
    const auto wheel = Store("wheel.SPARK", {});
    const auto axle = Store("axle.SPARK", {{"wheel.SPARK", 2}});
    const pdm::Vault::User ada{"ada", pdm::Role::Administrator};
    vault->SetState(ada, {wheel, axle}, pdm::State::Released, "First");
    vault->Revise(ben, {wheel}, "Stronger");
    Store("wheel.SPARK", {}, wheel);
    Connect();
    SelectFile(QStringLiteral("wheel.SPARK"));
    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmOrdersDialog"));
        const auto* state = dialog.findChild<QLabel*>(QStringLiteral("pdmOrderState"));
        auto* impact = dialog.findChild<QTableWidget*>(QStringLiteral("pdmOrderImpact"));
        const auto* news = dialog.findChild<QPushButton*>(QStringLiteral("pdmOrderNew"));
        const auto click = [&](const char* name) {
            auto* button = dialog.findChild<QPushButton*>(QString::fromLatin1(name));
            ASSERT_TRUE(QTest::qWaitFor([&]() { return button->isEnabled(); }, 20000)) << name << ": " << state->text().toStdString();
            button->click();
            ASSERT_TRUE(QTest::qWaitFor([&]() { return news->isEnabled(); }, 20000));
        };
        Next<QDialog>([](QDialog& text) {
            ASSERT_EQ(text.objectName(), QStringLiteral("pdmOrderTextDialog"));
            Type(text, "pdmOrderTitle", QStringLiteral("Stronger wheel"));
            text.findChild<QPlainTextEdit*>()->setPlainText(QStringLiteral("The first one broke"));
            EXPECT_TRUE(text.findChild<QCheckBox*>(QStringLiteral("pdmOrderTakesFiles"))->isVisible());
            text.accept();
        });
        click("pdmOrderNew"); // With the selected file
        EXPECT_EQ(dialog.findChild<QTableWidget*>(QStringLiteral("pdmOrderFiles"))->rowCount(), 1);
        ASSERT_EQ(impact->rowCount(), 1) << state->text().toStdString();
        EXPECT_EQ(impact->item(0, 5)->text(), QStringLiteral("Holds the old version: decide"));
        dialog.findChild<QTabWidget*>()->setCurrentWidget(impact);
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QStringLiteral("/pdm-orders.png"));
        }
        NextText(QStringLiteral("Look at the spokes, which are thicker now, and at the hub, because the first wheel broke there under load in the test"));
        click("pdmOrderToReview");
        NextText({});
        click("pdmOrderApprove");
        EXPECT_TRUE(state->text().contains(QStringLiteral("holds an old version"))) << state->text().toStdString();
        impact->selectRow(0);
        NextText(QStringLiteral("Strong enough"));
        click("pdmOrderKeep");
        NextText({});
        click("pdmOrderApprove");
        NextText({});
        click("pdmOrderRelease");
        EXPECT_EQ(dialog.findChild<QTableWidget*>(QStringLiteral("pdmOrders"))->item(0, 2)->text(), QStringLiteral("Released")) << state->text().toStdString();
        const auto* record = dialog.findChild<QTableWidget*>(QStringLiteral("pdmOrderRecord"));
        EXPECT_EQ(record->rowCount(), 6);
        dialog.findChild<QTabWidget*>()->setCurrentIndex(2);
        QCoreApplication::processEvents();
        for (int i = 0; i < record->rowCount(); ++i) {
            EXPECT_LE(record->rowHeight(i), 5 * record->fontMetrics().lineSpacing()) << "row " << i;
        }
        EXPECT_GE(record->rowHeight(2), 2 * record->fontMetrics().lineSpacing()) << "a long reason goes over several lines";
        EXPECT_EQ(record->horizontalScrollBar()->maximum(), 0);
        EXPECT_GT(record->columnWidth(4), record->fontMetrics().horizontalAdvance(QStringLiteral("Bracket Drawing.spark3ddraw")));
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QStringLiteral("/pdm-orders-record.png"));
        }
        dialog.reject();
    });
    Click("pdmOrdersButton");
    Settle();
    EXPECT_EQ(vault->Files({wheel}).front().state, pdm::State::Released);
}

TEST_F(DesktopPdmStructureTest, ANewNameIsNotTheOldNameOfAnother) {
    Store("bracket.spark3d", {});
    Connect();
    AddBox(10, 20, 30);
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmNewFileDialog"));
        Type(dialog, "pdmNewName", QStringLiteral("Bracket"));
        dialog.accept();
        EXPECT_TRUE(dialog.isVisible());
        const auto labels = dialog.findChildren<QLabel*>();
        EXPECT_TRUE(std::ranges::any_of(labels, [](const auto* label) { return label->text().contains(QStringLiteral("bracket.spark3d")); }));
        dialog.reject();
    });
    Click("pdmAddDocumentButton");
    Settle();
    EXPECT_EQ(vault->FilesIn(0).size(), 1u);
}

TEST_F(DesktopPdmStructureTest, TheTabNamesTheBranch) {
    Connect();
    AddPart(QStringLiteral("pin"), false);
    const auto* tab = workspace.findChild<QToolButton*>(QStringLiteral("documentTab"));
    EXPECT_EQ(tab->text(), QStringLiteral("pin"));
    vault->StartBranch(ben, "Lighter", {vault->FilesAt({"pin.SPARK"}).front().id});
    Page().OpenFromVault(vault->FilesAt({"Branches/Lighter/pin.SPARK"}).front().id, QStringLiteral("Branches/Lighter/pin.SPARK"));
    Settle();
    const auto shown = [&]() {
        QStringList texts;
        for (const auto* each : workspace.findChildren<QToolButton*>()) {
            texts << each->text();
        }
        return texts;
    };
    EXPECT_TRUE(shown().contains(QStringLiteral("pin (branch Lighter)"))) << shown().join(QStringLiteral(" | ")).toStdString();
    EXPECT_TRUE(shown().contains(QStringLiteral("pin")));
}

TEST_F(DesktopPdmStructureTest, ABranchIsTakenOver) {
    const auto wheel = Store("wheel.SPARK", {});
    Store("axle.SPARK", {{"wheel.SPARK", 2}});
    Connect();
    SelectFile(QStringLiteral("axle.SPARK"));
    const auto see = [&](const std::function<void(QDialog&, const std::function<void(const char*)>&, QTableWidget&)>& use) {
        Next<QDialog>([&, use](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmBranchesDialog"));
            const auto* state = dialog.findChild<QLabel*>(QStringLiteral("pdmBranchState"));
            const auto* branches = dialog.findChild<QTableWidget*>(QStringLiteral("pdmBranches"));
            ASSERT_TRUE(QTest::qWaitFor([&]() { return branches->isEnabled(); }, 20000));
            use(dialog, [&](const char* name) {
                auto* button = dialog.findChild<QPushButton*>(QString::fromLatin1(name));
                std::string chosen;
                const auto* list = dialog.findChild<QTableWidget*>(QStringLiteral("pdmBranchFiles"));
                for (const auto& row : list->selectionModel()->selectedRows()) {
                    chosen += ' ' + std::to_string(row.row());
                }
                ASSERT_TRUE(button->isEnabled()) << name << ": " << state->text().toStdString() << "\nChosen rows:" << chosen
                                                 << ", keys held: " << QGuiApplication::keyboardModifiers().toInt();
                button->click();
                ASSERT_TRUE(QTest::qWaitFor([&]() { return branches->isEnabled(); }, 20000)) << state->text().toStdString();
            }, *dialog.findChild<QTableWidget*>(QStringLiteral("pdmBranchFiles")));
        });
        Click("pdmBranchesButton");
        Settle();
    };
    see([&](QDialog&, const auto& click, QTableWidget& files) {
        NextText(QStringLiteral("Lighter"));
        click("pdmBranchStart");
        EXPECT_EQ(files.rowCount(), 2);
        click("pdmBranchShow");
    });
    SelectFile(QStringLiteral("axle.SPARK")); // The one in the branch, whose folder is open now
    EXPECT_EQ(Text("pdmUses", 0, 0), "Branches/Lighter/wheel.SPARK");
    Store("Branches/Lighter/wheel.SPARK", {}, vault->FilesAt({"Branches/Lighter/wheel.SPARK"}).front().id);
    Store("wheel.SPARK", {}, wheel);
    const auto wanted = vault->FilesAt({"Branches/Lighter/wheel.SPARK"}).front().content;
    see([&](QDialog& dialog, const auto& click, QTableWidget& files) {
        EXPECT_EQ(files.item(1, 5)->text(), QStringLiteral("Both changed: choose one"));
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QStringLiteral("/pdm-branches.png"));
        }
        const auto* state = dialog.findChild<QLabel*>(QStringLiteral("pdmBranchState"));
        NextText({});
        click("pdmBranchTakeOver");
        EXPECT_TRUE(state->text().contains(QStringLiteral("Choose which one"))) << state->text().toStdString();
        files.selectRow(1);
        click("pdmBranchTake");
        NextText(QStringLiteral("Half the weight"));
        click("pdmBranchTakeOver");
        EXPECT_TRUE(state->text().contains(QStringLiteral("now has the changes"))) << state->text().toStdString();
        dialog.reject();
    });
    EXPECT_EQ(vault->Files({wheel}).front().content, wanted);
    EXPECT_EQ(vault->Files({wheel}).front().version, 3);
}

TEST_F(DesktopPdmStructureTest, StorageRepairsAndCleansUp) {
    Connect();
    AddPart(QStringLiteral("bracket.SPARK"), false);
    const auto content = vault->FilesAt({"bracket.SPARK"}).front().content;
    QFile stored(QString::fromStdU16String(vault->ContentPath(content).u16string()));
    ASSERT_TRUE(stored.open(QIODevice::WriteOnly) && stored.write("damaged") == 7);
    stored.close();
    const std::string unused(64, 'a');
    const auto upload = vault->ContentPath(unused);
    std::filesystem::create_directories(upload.parent_path());
    QFile old(QString::fromStdU16String(upload.u16string()));
    ASSERT_TRUE(old.open(QIODevice::WriteOnly) && old.write("old") == 3);
    old.close();
    std::filesystem::last_write_time(upload, std::filesystem::file_time_type::clock::now() - std::chrono::days(30));

    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmStorageDialog"));
        const auto* state = dialog.findChild<QLabel*>(QStringLiteral("pdmStorageState"));
        const auto* problems = dialog.findChild<QTableWidget*>(QStringLiteral("pdmStorageProblems"));
        const auto click = [&](const char* name) {
            auto* button = dialog.findChild<QPushButton*>(QString::fromLatin1(name));
            ASSERT_TRUE(QTest::qWaitFor([&]() { return button->isEnabled(); }, 20000)) << name << ": " << state->text().toStdString();
            button->click();
            ASSERT_TRUE(QTest::qWaitFor([&]() { return dialog.findChild<QPushButton*>(QStringLiteral("pdmStorageCheck"))->isEnabled(); }, 20000));
        };
        click("pdmStorageCheck");
        ASSERT_EQ(problems->rowCount(), 1) << state->text().toStdString();
        EXPECT_EQ(problems->item(0, 0)->text(), QStringLiteral("bracket.SPARK"));
        EXPECT_EQ(problems->item(0, 3)->text(), QStringLiteral("Damaged"));
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QStringLiteral("/pdm-storage.png"));
        }
        click("pdmStorageRepair");
        EXPECT_EQ(problems->rowCount(), 0) << state->text().toStdString();
        Answer(QMessageBox::Yes);
        click("pdmStorageCleanUp");
        EXPECT_FALSE(std::filesystem::exists(upload)) << state->text().toStdString();
        dialog.reject();
    });
    Click("pdmStorageButton");
    Settle();
    EXPECT_TRUE(vault->Storage().problems.empty());
}

TEST_F(DesktopPdmStructureTest, ListsAreMadeForFingersOnATablet) {
    Store("wheel.SPARK", {});
    Store("axle.SPARK", {{"wheel.SPARK", 2}});
    Connect();
    workspace.UseByTouch(true);
    Click("pdmRefreshButton"); // In Tablet mode, this only opens the window.
    Settle();
    touch = workspace.window()->findChild<QWidget*>(QStringLiteral("pdmTouchWindow"));
    ASSERT_NE(touch, nullptr);
    SelectFile(QStringLiteral("axle.SPARK"));
    const auto picture = [](QDialog& dialog, const char* name) {
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QLatin1Char('/') + QString::fromLatin1(name));
        }
    };
    See("pdmPartsListButton", [&](QTreeWidget& levels, QTreeWidget&, QDialog& dialog) {
        picture(dialog, "touch-parts.png");
        EXPECT_GE(levels.visualItemRect(levels.topLevelItem(0)).height(), 44);
        for (int i = 0; i < levels.columnCount(); ++i) {
            EXPECT_GE(levels.columnWidth(i), levels.header()->sectionSizeHint(i)) << i;
        }
    });
    Next<QDialog>([&](QDialog& dialog) {
        auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("pdmPartVersions"));
        ASSERT_NE(table, nullptr);
        picture(dialog, "touch-versions.png");
        EXPECT_GE(table->rowHeight(0), 44);
        for (int i = 0; i < table->columnCount(); ++i) {
            EXPECT_GE(table->columnWidth(i), table->horizontalHeader()->sectionSizeHint(i)) << i;
        }
        dialog.reject();
    });
    Give("pdmPartVersionsButton");
    Settle();
    Next<QDialog>([&](QDialog& dialog) {
        auto* branches = dialog.findChild<QTableWidget*>(QStringLiteral("pdmBranches"));
        auto* files = dialog.findChild<QTableWidget*>(QStringLiteral("pdmBranchFiles"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return branches->isEnabled(); }, 20000));
        NextText(QStringLiteral("Lighter"));
        dialog.findChild<QPushButton*>(QStringLiteral("pdmBranchStart"))->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return branches->isEnabled(); }, 20000));
        ASSERT_EQ(files->rowCount(), 2);
        picture(dialog, "touch-branches.png");
        EXPECT_GT(branches->columnWidth(0), 300) << "the name takes the room that is left";
        EXPECT_GE(files->rowHeight(1), 44) << "also for lines that come later";
        EXPECT_EQ(files->selectionMode(), QAbstractItemView::MultiSelection);
        EXPECT_EQ(branches->selectionMode(), QAbstractItemView::SingleSelection);
        dialog.reject();
    });
    Give("pdmBranchesButton");
    Settle();
    workspace.UseByTouch(false);
}

} // namespace
