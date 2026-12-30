// Find Sizes, which looks for the sizes that meet goals such as a weight.
#include "parameter_units.hpp"
#include "spark3d/document/goal_seek.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::GoalKind;
using document::Measure;

enum SizeColumn { kUse, kNow, kLeast, kMost, kFound };
enum GoalColumn { kMeasured, kHow, kValue, kNowMeasured, kReached };

QTableWidgetItem* ReadOnly(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    return item;
}

QString Number(double value) {
    return QString::number(value, 'g', 6);
}

/// How many lengths are multiplied in what a goal measures: 3 for a volume.
int LengthsIn(Measure measure) {
    switch (measure) {
    case Measure::Mass:
    case Measure::Parameter: return 0;
    case Measure::Volume: return 3;
    case Measure::Area: return 2;
    default: return 1;
    }
}

QTableWidget* MakeTable(QWidget* parent, const char* name, const QStringList& headings) {
    auto* table = new QTableWidget(0, static_cast<int>(headings.size()), parent);
    table->setObjectName(QString::fromLatin1(name));
    table->setHorizontalHeaderLabels(headings);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    return table;
}

} // namespace

void DesktopWorkspace::OnFindSizes() {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("goalDialog"));
    dialog.setWindowTitle(tr("Find Sizes"));
    dialog.resize(680, 560);
    auto* layout = new QVBoxLayout(&dialog);
    const auto say = [&](const char* name, const QString& text) {
        auto* label = new QLabel(text, &dialog);
        label->setObjectName(QString::fromLatin1(name));
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        layout->addWidget(label);
        return label;
    };

    // What may change: the parameters, and then every length and angle of the model.
    say("sizesHint", tr("Check the sizes that may change, and say how far:"));
    std::vector<document::FreeSize> sizes;
    std::vector<QString> names;
    std::vector<double> factors; // From the numbers of the window to those of the model
    const ParameterUnits units(session_);
    const double unit = document::MillimetersIn(units.Unit());
    const auto parameters = session_.ListGlobalParameters();
    for (const auto& p : parameters) {
        sizes.push_back({{}, p.name, p.value, 0.0, 0.0});
        names.push_back(QString::fromStdString(p.name));
        factors.push_back(units.Factor(units.KindOf(p.name)));
    }
    for (const auto& value : document::ModelValues(session_)) {
        if (value.formula.empty() && value.kind != document::ValueKind::Number) {
            sizes.push_back({value.featureId, value.parameter, value.value, 0.0, 0.0});
            names.push_back(QStringLiteral("%1: %2").arg(QString::fromStdString(value.featureName), tr(value.label.c_str())));
            factors.push_back(units.Factor(value.kind));
        }
    }
    auto* table = MakeTable(&dialog, "goalSizes", {tr("Size"), tr("Now"), tr("Smallest"), tr("Largest"), tr("Found")});
    table->setRowCount(static_cast<int>(sizes.size()));
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto index = static_cast<std::size_t>(row);
        const double now = sizes[index].value / factors[index];
        auto* use = ReadOnly(names[index]);
        use->setFlags(use->flags() | Qt::ItemIsUserCheckable);
        use->setCheckState(Qt::Unchecked);
        table->setItem(row, kUse, use);
        table->setItem(row, kNow, ReadOnly(Number(now)));
        table->setItem(row, kLeast, new QTableWidgetItem(Number(now == 0.0 ? 0.0 : now > 0.0 ? now / 2.0 : now * 2.0)));
        table->setItem(row, kMost, new QTableWidgetItem(Number(now == 0.0 ? 10.0 : now > 0.0 ? now * 2.0 : now / 2.0)));
        table->setItem(row, kFound, ReadOnly({}));
    }
    layout->addWidget(table, 3);

    say("goalsHint", tr("What to reach. Lengths are in %1, areas in %1\u00b2, volumes in %1\u00b3 and masses in g:").arg(QLatin1String(document::SymbolOf(units.Unit()))));
    auto* goals = MakeTable(&dialog, "goalList", {tr("Goal"), tr("Should be"), tr("Value"), tr("Now"), tr("Found")});
    goals->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(goals, 2);

    auto* row = new QHBoxLayout;
    const auto button = [&](const char* name, const QString& text) {
        auto* out = new QPushButton(text, &dialog);
        out->setObjectName(QString::fromLatin1(name));
        out->setAutoDefault(false);
        row->addWidget(out);
        return out;
    };
    auto* add = button("addGoal", tr("Add Goal"));
    auto* remove = button("removeGoal", tr("Remove Goal"));
    row->addStretch();
    row->addWidget(new QLabel(tr("Of:"), &dialog));
    auto* body = new QComboBox(&dialog);
    body->setObjectName(QStringLiteral("goalBody"));
    body->addItem(tr("All bodies"));
    for (const auto& each : session_.ListBodies()) {
        body->addItem(NameOfPart(each.id), QString::fromStdString(each.id));
    }
    row->addWidget(body);
    layout->addLayout(row);

    auto* note = say("goalNote", {});
    row = new QHBoxLayout;
    auto* find = button("findSizes", tr("Find"));
    auto* stop = button("stopFinding", tr("Stop"));
    row->addStretch();
    auto* use = button("useSizes", tr("Use These Sizes"));
    auto* close = button("closeGoals", tr("Close"));
    layout->addLayout(row);
    use->setEnabled(false);
    stop->setEnabled(false);

    std::map<std::string, double> densities; // The search runs beside the window, which must not be asked then.
    for (const auto& each : session_.ListBodies()) {
        densities[each.id] = MaterialOfBody(each.id).density;
    }
    std::vector<int> chosen; // Rows of the sizes that the search may change
    std::optional<document::GoalResult> found;
    const auto factorOf = [&](const QComboBox* what) {
        const auto measure = static_cast<Measure>(what->currentData().toInt());
        return measure == Measure::Parameter ? units.Factor(units.KindOf(what->currentText().toStdString())) : std::pow(unit, LengthsIn(measure));
    };
    const auto factorOfGoal = [&](int at) { return factorOf(qobject_cast<QComboBox*>(goals->cellWidget(at, kMeasured))); };
    const auto read = [&]() {
        document::GoalSearch out;
        chosen.clear();
        for (int i = 0; i < table->rowCount(); ++i) {
            if (table->item(i, kUse)->checkState() == Qt::Checked) {
                auto size = sizes[static_cast<std::size_t>(i)];
                bool isLeast = false;
                bool isMost = false;
                size.least = table->item(i, kLeast)->text().toDouble(&isLeast);
                size.most = table->item(i, kMost)->text().toDouble(&isMost);
                if (!isLeast || !isMost) {
                    size.least = std::nan(""); // Refused with a reason
                }
                size.least *= factors[static_cast<std::size_t>(i)];
                size.most *= factors[static_cast<std::size_t>(i)];
                out.sizes.push_back(size);
                chosen.push_back(i);
            }
        }
        for (int i = 0; i < goals->rowCount(); ++i) {
            const auto* what = qobject_cast<QComboBox*>(goals->cellWidget(i, kMeasured));
            document::Goal goal;
            goal.measure = static_cast<Measure>(what->currentData().toInt());
            if (goal.measure == Measure::Parameter) {
                goal.parameter = what->currentText().toStdString();
            }
            goal.kind = static_cast<GoalKind>(qobject_cast<QComboBox*>(goals->cellWidget(i, kHow))->currentIndex());
            goal.value = qobject_cast<QDoubleSpinBox*>(goals->cellWidget(i, kValue))->value() * factorOf(what);
            out.goals.push_back(std::move(goal));
        }
        out.bodyId = body->currentData().toString().toStdString();
        out.densityOf = [&densities](const std::string& id) {
            const auto known = densities.find(id);
            return known == densities.end() ? 1000.0 : known->second;
        };
        return out;
    };
    const auto refresh = [&]() {
        found.reset();
        use->setEnabled(false);
        note->clear();
        for (int i = 0; i < table->rowCount(); ++i) {
            table->item(i, kFound)->setText({});
        }
        const auto measured = document::MeasureGoals(session_, read());
        for (int i = 0; i < goals->rowCount(); ++i) {
            const int kind = qobject_cast<QComboBox*>(goals->cellWidget(i, kHow))->currentIndex();
            goals->cellWidget(i, kValue)->setEnabled(kind < static_cast<int>(GoalKind::Smallest));
            goals->setItem(i, kNowMeasured, ReadOnly(measured ? Number(measured.value[static_cast<std::size_t>(i)] / factorOfGoal(i)) : QString()));
            goals->setItem(i, kReached, ReadOnly({}));
        }
        if (!measured && goals->rowCount() > 0) {
            note->setText(QString::fromStdString(measured.error));
        }
    };
    const auto addGoal = [&]() {
        const int at = goals->rowCount();
        goals->insertRow(at);
        auto* what = new QComboBox(goals);
        what->setObjectName(QStringLiteral("goalMeasure%1").arg(at));
        for (const auto& [measure, text] : {std::pair{Measure::Mass, tr("Mass")}, std::pair{Measure::Volume, tr("Volume")},
                                            std::pair{Measure::Area, tr("Surface area")}, std::pair{Measure::SizeX, tr("Overall size in X")},
                                            std::pair{Measure::SizeY, tr("Overall size in Y")}, std::pair{Measure::SizeZ, tr("Overall size in Z")},
                                            std::pair{Measure::CenterX, tr("Center of mass, X")}, std::pair{Measure::CenterY, tr("Center of mass, Y")},
                                            std::pair{Measure::CenterZ, tr("Center of mass, Z")}}) {
            what->addItem(text, static_cast<int>(measure));
        }
        for (const auto& p : parameters) {
            what->addItem(QString::fromStdString(p.name), static_cast<int>(Measure::Parameter));
        }
        auto* how = new QComboBox(goals);
        how->setObjectName(QStringLiteral("goalKind%1").arg(at));
        how->addItems({tr("exactly"), tr("at most"), tr("at least"), tr("as small as possible"), tr("as large as possible")});
        auto* value = new QDoubleSpinBox(goals);
        value->setObjectName(QStringLiteral("goalValue%1").arg(at));
        value->setRange(-1.0e12, 1.0e12);
        value->setDecimals(units.Unit() == document::LengthUnit::Inch ? 5 : 3);
        value->setButtonSymbols(QAbstractSpinBox::NoButtons);
        value->setMinimumWidth(110);
        goals->setCellWidget(at, kMeasured, what);
        goals->setCellWidget(at, kHow, how);
        goals->setCellWidget(at, kValue, value);
        // A new goal starts from what the model has now.
        const auto start = [&, what, value]() {
            document::GoalSearch one = read();
            document::Goal goal;
            goal.measure = static_cast<Measure>(what->currentData().toInt());
            goal.parameter = goal.measure == Measure::Parameter ? what->currentText().toStdString() : std::string();
            one.goals = {goal};
            if (const auto now = document::MeasureGoals(session_, one)) {
                value->setValue(now.value.front() / factorOf(what));
            }
            refresh();
        };
        connect(what, &QComboBox::currentIndexChanged, &dialog, start);
        connect(how, &QComboBox::currentIndexChanged, &dialog, refresh);
        connect(value, &QDoubleSpinBox::valueChanged, &dialog, refresh);
        start();
        goals->setCurrentCell(at, kHow);
    };
    connect(add, &QPushButton::clicked, &dialog, addGoal);
    connect(remove, &QPushButton::clicked, &dialog, [&]() {
        goals->removeRow(goals->currentRow() >= 0 ? goals->currentRow() : goals->rowCount() - 1);
        refresh();
    });
    connect(body, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(table, &QTableWidget::itemChanged, &dialog, [&](QTableWidgetItem* item) {
        if (item->column() != kFound && item->column() != kNow) {
            refresh();
        }
    });

    std::atomic<bool> stopped = false;
    connect(stop, &QPushButton::clicked, &dialog, [&]() { stopped = true; });
    connect(find, &QPushButton::clicked, &dialog, [&]() {
        refresh();
        const auto search = read();
        stopped = false;
        for (QWidget* each : std::initializer_list<QWidget*>{table, goals, add, remove, body, find, close}) {
            each->setEnabled(false);
        }
        stop->setEnabled(true);
        std::atomic<int> tries = 0;
        auto work = std::async(std::launch::async, [&]() {
            return document::FindSizes(session_, search, [&](int count) {
                tries = count;
                return !stopped;
            });
        });
        QEventLoop loop;
        QTimer poll;
        connect(&poll, &QTimer::timeout, &loop, [&]() {
            note->setText(stopped ? tr("Stopping\u2026") : tr("Trying sizes, %1 so far\u2026").arg(tries.load()));
            if (work.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                loop.quit();
            }
        });
        poll.start(20);
        loop.exec();
        poll.stop();
        const auto result = work.get();
        for (QWidget* each : std::initializer_list<QWidget*>{table, goals, add, remove, body, find, close}) {
            each->setEnabled(true);
        }
        stop->setEnabled(false);
        if (!result) {
            note->setText(QString::fromStdString(result.error) + QLatin1Char('.'));
            return;
        }
        for (std::size_t i = 0; i < chosen.size(); ++i) {
            table->item(chosen[i], kFound)->setText(Number(result.value.sizes[i] / factors[static_cast<std::size_t>(chosen[i])]));
        }
        for (int i = 0; i < goals->rowCount(); ++i) {
            const auto at = static_cast<std::size_t>(i);
            goals->item(i, kReached)->setText(Number(result.value.measured[at] / factorOfGoal(i)) + (result.value.met[at] ? QString() : tr(", missed")));
        }
        note->setText(result.value.AllMet() ? tr("Found after %1 tries.").arg(result.value.tries)
                                            : tr("Not every goal can be met within these limits. These sizes come closest."));
        found = result.value;
        use->setEnabled(true);
    });
    connect(use, &QPushButton::clicked, &dialog, [&]() {
        const auto search = read();
        const auto done = document::UseSizes(session_, search.sizes, found->sizes);
        if (!done.ok) {
            note->setText(QString::fromStdString(done.error));
            return;
        }
        emit DocumentMutated();
        emit StatusMessage(tr("The model has the new sizes."));
        dialog.accept();
    });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    // A search that still runs stops first, and the window waits for it.
    connect(&dialog, &QDialog::finished, &dialog, [&]() { stopped = true; });
    addGoal();
    dialog.exec();
}

} // namespace spark3d::ui::desktop
