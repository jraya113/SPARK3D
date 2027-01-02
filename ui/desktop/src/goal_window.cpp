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

/// The window that looks for sizes that meet goals
class GoalWindow {
public:
    explicit GoalWindow(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    QLabel* Say(const char* name, const QString& text);
    void BuildSizes();
    void BuildGoals();
    QPushButton* Button(const char* name, const QString& text);
    void BuildButtons();
    double FactorOf(const QComboBox* what);
    double FactorOfGoal(int at);
    document::GoalSearch Read();
    void Refresh();
    void AddGoal();
    void OnFind();
    void OnUse();

    DesktopWorkspace& workspace_;
    QDialog dialog_{&workspace_};
    QVBoxLayout* layout_ = nullptr;
    std::vector<document::FreeSize> sizes_;
    std::vector<double> factors_; // From the numbers of the window to those of the model
    ParameterUnits units_{workspace_.session_};
    double unit_ = 0.0;
    std::vector<document::GlobalParameter> parameters_;
    QTableWidget* table_ = nullptr;
    QTableWidget* goals_ = nullptr;
    QHBoxLayout* row_ = nullptr;
    QPushButton* addButton_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QComboBox* body_ = nullptr;
    QLabel* note_ = nullptr;
    QPushButton* findButton_ = nullptr;
    QPushButton* stopButton_ = nullptr;
    QPushButton* useButton_ = nullptr;
    QPushButton* closeButton_ = nullptr;
    std::map<std::string, double> densities_; // The search runs beside the window, which must not be asked then.
    std::vector<int> chosen_; // Rows of the sizes that the search may change
    std::optional<document::GoalResult> found_;
    std::atomic<bool> stopped_ = false;
};

void GoalWindow::Run() {
    dialog_.setObjectName(QStringLiteral("goalDialog"));
    dialog_.setWindowTitle(DesktopWorkspace::tr("Find Sizes"));
    dialog_.resize(680, 560);
    layout_ = new QVBoxLayout(&dialog_);

    // What may change: the parameters, and then every length and angle of the model.
    BuildSizes();

    BuildGoals();

    BuildButtons();

    for (const auto& each : workspace_.session_.ListBodies()) {
        densities_[each.id] = workspace_.MaterialOfBody(each.id).density;
    }
    QObject::connect(addButton_, &QPushButton::clicked, &dialog_, [this]() { AddGoal(); });
    QObject::connect(removeButton_, &QPushButton::clicked, &dialog_, [&]() {
        goals_->removeRow(goals_->currentRow() >= 0 ? goals_->currentRow() : goals_->rowCount() - 1);
        Refresh();
    });
    QObject::connect(body_, &QComboBox::currentIndexChanged, &dialog_, [this]() { Refresh(); });
    QObject::connect(table_, &QTableWidget::itemChanged, &dialog_, [&](QTableWidgetItem* item) {
        if (item->column() != kFound && item->column() != kNow) {
            Refresh();
        }
    });

    QObject::connect(stopButton_, &QPushButton::clicked, &dialog_, [&]() { stopped_ = true; });
    QObject::connect(findButton_, &QPushButton::clicked, &dialog_, [this] { OnFind(); });
    QObject::connect(useButton_, &QPushButton::clicked, &dialog_, [this] { OnUse(); });
    QObject::connect(closeButton_, &QPushButton::clicked, &dialog_, &QDialog::reject);
    // A search that still runs stops first, and the window waits for it.
    QObject::connect(&dialog_, &QDialog::finished, &dialog_, [&]() { stopped_ = true; });
    AddGoal();
    dialog_.exec();
}

QLabel* GoalWindow::Say(const char* name, const QString& text) {
    auto* label = new QLabel(text, &dialog_);
    label->setObjectName(QString::fromLatin1(name));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    layout_->addWidget(label);
    return label;
}

void GoalWindow::BuildSizes() {
    Say("sizesHint", DesktopWorkspace::tr("Check the sizes that may change, and say how far:"));
    std::vector<QString> names;
    unit_ = document::MillimetersIn(units_.Unit());
    parameters_ = workspace_.session_.ListGlobalParameters();
    for (const auto& p : parameters_) {
        sizes_.push_back({{}, p.name, p.value, 0.0, 0.0});
        names.push_back(QString::fromStdString(p.name));
        factors_.push_back(units_.Factor(units_.KindOf(p.name)));
    }
    for (const auto& value : document::ModelValues(workspace_.session_)) {
        if (value.formula.empty() && value.kind != document::ValueKind::Number) {
            sizes_.push_back({value.featureId, value.parameter, value.value, 0.0, 0.0});
            names.push_back(QStringLiteral("%1: %2").arg(QString::fromStdString(value.featureName), DesktopWorkspace::tr(value.label.c_str())));
            factors_.push_back(units_.Factor(value.kind));
        }
    }
    table_ = MakeTable(&dialog_, "goalSizes",
                       {DesktopWorkspace::tr("Size"), DesktopWorkspace::tr("Now"), DesktopWorkspace::tr("Smallest"),
                        DesktopWorkspace::tr("Largest"), DesktopWorkspace::tr("Found")});
    table_->setRowCount(static_cast<int>(sizes_.size()));
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto index = static_cast<std::size_t>(row);
        const double now = sizes_[index].value / factors_[index];
        auto* use = ReadOnly(names[index]);
        use->setFlags(use->flags() | Qt::ItemIsUserCheckable);
        use->setCheckState(Qt::Unchecked);
        table_->setItem(row, kUse, use);
        table_->setItem(row, kNow, ReadOnly(Number(now)));
        table_->setItem(row, kLeast, new QTableWidgetItem(Number(now == 0.0 ? 0.0 : now > 0.0 ? now / 2.0
                                                                                              : now * 2.0)));
        table_->setItem(row, kMost, new QTableWidgetItem(Number(now == 0.0 ? 10.0 : now > 0.0 ? now * 2.0
                                                                                              : now / 2.0)));
        table_->setItem(row, kFound, ReadOnly({}));
    }
    layout_->addWidget(table_, 3);
}

void GoalWindow::BuildGoals() {
    Say("goalsHint",
        DesktopWorkspace::tr("What to reach. Lengths are in %1, areas in %1\u00b2, volumes in %1\u00b3 and masses in g:")
            .arg(QLatin1String(document::SymbolOf(units_.Unit()))));
    goals_ = MakeTable(&dialog_, "goalList",
                       {DesktopWorkspace::tr("Goal"), DesktopWorkspace::tr("Should be"), DesktopWorkspace::tr("Value"),
                        DesktopWorkspace::tr("Now"), DesktopWorkspace::tr("Found")});
    goals_->setSelectionMode(QAbstractItemView::SingleSelection);
    layout_->addWidget(goals_, 2);

    row_ = new QHBoxLayout;
    addButton_ = Button("addGoal", DesktopWorkspace::tr("Add Goal"));
    removeButton_ = Button("removeGoal", DesktopWorkspace::tr("Remove Goal"));
    row_->addStretch();
    row_->addWidget(new QLabel(DesktopWorkspace::tr("Of:"), &dialog_));
    body_ = new QComboBox(&dialog_);
    body_->setObjectName(QStringLiteral("goalBody"));
    body_->addItem(DesktopWorkspace::tr("All bodies"));
    for (const auto& each : workspace_.session_.ListBodies()) {
        body_->addItem(workspace_.NameOfPart(each.id), QString::fromStdString(each.id));
    }
    row_->addWidget(body_);
    layout_->addLayout(row_);
}

QPushButton* GoalWindow::Button(const char* name, const QString& text) {
    auto* out = new QPushButton(text, &dialog_);
    out->setObjectName(QString::fromLatin1(name));
    out->setAutoDefault(false);
    row_->addWidget(out);
    return out;
}

void GoalWindow::BuildButtons() {
    note_ = Say("goalNote", {});
    row_ = new QHBoxLayout;
    findButton_ = Button("findSizes", DesktopWorkspace::tr("Find"));
    stopButton_ = Button("stopFinding", DesktopWorkspace::tr("Stop"));
    row_->addStretch();
    useButton_ = Button("useSizes", DesktopWorkspace::tr("Use These Sizes"));
    closeButton_ = Button("closeGoals", DesktopWorkspace::tr("Close"));
    layout_->addLayout(row_);
    useButton_->setEnabled(false);
    stopButton_->setEnabled(false);
}

double GoalWindow::FactorOf(const QComboBox* what) {
    const auto measure = static_cast<Measure>(what->currentData().toInt());
    return measure == Measure::Parameter ? units_.Factor(units_.KindOf(what->currentText().toStdString())) : std::pow(unit_, LengthsIn(measure));
}

double GoalWindow::FactorOfGoal(int at) {
    return FactorOf(qobject_cast<QComboBox*>(goals_->cellWidget(at, kMeasured)));
}

document::GoalSearch GoalWindow::Read() {
    document::GoalSearch out;
    chosen_.clear();
    for (int i = 0; i < table_->rowCount(); ++i) {
        if (table_->item(i, kUse)->checkState() == Qt::Checked) {
            auto size = sizes_[static_cast<std::size_t>(i)];
            bool isLeast = false;
            bool isMost = false;
            size.least = table_->item(i, kLeast)->text().toDouble(&isLeast);
            size.most = table_->item(i, kMost)->text().toDouble(&isMost);
            if (!isLeast || !isMost) {
                size.least = std::nan(""); // Refused with a reason
            }
            size.least *= factors_[static_cast<std::size_t>(i)];
            size.most *= factors_[static_cast<std::size_t>(i)];
            out.sizes.push_back(size);
            chosen_.push_back(i);
        }
    }
    for (int i = 0; i < goals_->rowCount(); ++i) {
        const auto* what = qobject_cast<QComboBox*>(goals_->cellWidget(i, kMeasured));
        document::Goal goal;
        goal.measure = static_cast<Measure>(what->currentData().toInt());
        if (goal.measure == Measure::Parameter) {
            goal.parameter = what->currentText().toStdString();
        }
        goal.kind = static_cast<GoalKind>(qobject_cast<QComboBox*>(goals_->cellWidget(i, kHow))->currentIndex());
        goal.value = qobject_cast<QDoubleSpinBox*>(goals_->cellWidget(i, kValue))->value() * FactorOf(what);
        out.goals.push_back(std::move(goal));
    }
    out.bodyId = body_->currentData().toString().toStdString();
    out.densityOf = [this](const std::string& id) {
        const auto known = densities_.find(id);
        return known == densities_.end() ? 1000.0 : known->second;
    };
    return out;
}

void GoalWindow::Refresh() {
    found_.reset();
    useButton_->setEnabled(false);
    note_->clear();
    for (int i = 0; i < table_->rowCount(); ++i) {
        table_->item(i, kFound)->setText({});
    }
    const auto measured = document::MeasureGoals(workspace_.session_, Read());
    for (int i = 0; i < goals_->rowCount(); ++i) {
        const int kind = qobject_cast<QComboBox*>(goals_->cellWidget(i, kHow))->currentIndex();
        goals_->cellWidget(i, kValue)->setEnabled(kind < static_cast<int>(GoalKind::Smallest));
        goals_->setItem(i, kNowMeasured, ReadOnly(measured ? Number(measured.value[static_cast<std::size_t>(i)] / FactorOfGoal(i)) : QString()));
        goals_->setItem(i, kReached, ReadOnly({}));
    }
    if (!measured && goals_->rowCount() > 0) {
        note_->setText(QString::fromStdString(measured.error));
    }
}

void GoalWindow::AddGoal() {
    const int at = goals_->rowCount();
    goals_->insertRow(at);
    auto* what = new QComboBox(goals_);
    what->setObjectName(QStringLiteral("goalMeasure%1").arg(at));
    for (const auto& [measure, text] :
         {std::pair{Measure::Mass, DesktopWorkspace::tr("Mass")}, std::pair{Measure::Volume, DesktopWorkspace::tr("Volume")},
          std::pair{Measure::Area, DesktopWorkspace::tr("Surface area")},
          std::pair{Measure::SizeX, DesktopWorkspace::tr("Overall size in X")},
          std::pair{Measure::SizeY, DesktopWorkspace::tr("Overall size in Y")},
          std::pair{Measure::SizeZ, DesktopWorkspace::tr("Overall size in Z")},
          std::pair{Measure::CenterX, DesktopWorkspace::tr("Center of mass, X")},
          std::pair{Measure::CenterY, DesktopWorkspace::tr("Center of mass, Y")},
          std::pair{Measure::CenterZ, DesktopWorkspace::tr("Center of mass, Z")}}) {
        what->addItem(text, static_cast<int>(measure));
    }
    for (const auto& p : parameters_) {
        what->addItem(QString::fromStdString(p.name), static_cast<int>(Measure::Parameter));
    }
    auto* how = new QComboBox(goals_);
    how->setObjectName(QStringLiteral("goalKind%1").arg(at));
    how->addItems({DesktopWorkspace::tr("exactly"), DesktopWorkspace::tr("at most"), DesktopWorkspace::tr("at least"),
                   DesktopWorkspace::tr("as small as possible"), DesktopWorkspace::tr("as large as possible")});
    auto* value = new QDoubleSpinBox(goals_);
    value->setObjectName(QStringLiteral("goalValue%1").arg(at));
    value->setRange(-1.0e12, 1.0e12);
    value->setDecimals(units_.Unit() == document::LengthUnit::Inch ? 5 : 3);
    value->setButtonSymbols(QAbstractSpinBox::NoButtons);
    value->setMinimumWidth(110);
    goals_->setCellWidget(at, kMeasured, what);
    goals_->setCellWidget(at, kHow, how);
    goals_->setCellWidget(at, kValue, value);
    // A new goal starts from what the model has now.
    const auto start = [&, what, value]() {
        document::GoalSearch one = Read();
        document::Goal goal;
        goal.measure = static_cast<Measure>(what->currentData().toInt());
        goal.parameter = goal.measure == Measure::Parameter ? what->currentText().toStdString() : std::string();
        one.goals = {goal};
        if (const auto now = document::MeasureGoals(workspace_.session_, one)) {
            value->setValue(now.value.front() / FactorOf(what));
        }
        Refresh();
    };
    QObject::connect(what, &QComboBox::currentIndexChanged, &dialog_, start);
    QObject::connect(how, &QComboBox::currentIndexChanged, &dialog_, [this]() { Refresh(); });
    QObject::connect(value, &QDoubleSpinBox::valueChanged, &dialog_, [this]() { Refresh(); });
    start();
    goals_->setCurrentCell(at, kHow);
}

void GoalWindow::OnFind() {
    Refresh();
    const auto search = Read();
    stopped_ = false;
    for (QWidget* each : std::initializer_list<QWidget*>{table_, goals_, addButton_, removeButton_, body_, findButton_, closeButton_}) {
        each->setEnabled(false);
    }
    stopButton_->setEnabled(true);
    std::atomic<int> tries = 0;
    auto work = std::async(std::launch::async, [&]() {
        return document::FindSizes(workspace_.session_, search, [&](int count) {
            tries = count;
            return !stopped_;
        });
    });
    QEventLoop loop;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&]() {
        note_->setText(stopped_ ? DesktopWorkspace::tr("Stopping\u2026") : DesktopWorkspace::tr("Trying sizes, %1 so far\u2026").arg(tries.load()));
        if (work.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            loop.quit();
        }
    });
    poll.start(20);
    loop.exec();
    poll.stop();
    const auto result = work.get();
    for (QWidget* each : std::initializer_list<QWidget*>{table_, goals_, addButton_, removeButton_, body_, findButton_, closeButton_}) {
        each->setEnabled(true);
    }
    stopButton_->setEnabled(false);
    if (!result) {
        note_->setText(QString::fromStdString(result.error) + QLatin1Char('.'));
        return;
    }
    for (std::size_t i = 0; i < chosen_.size(); ++i) {
        table_->item(chosen_[i], kFound)->setText(Number(result.value.sizes[i] / factors_[static_cast<std::size_t>(chosen_[i])]));
    }
    for (int i = 0; i < goals_->rowCount(); ++i) {
        const auto at = static_cast<std::size_t>(i);
        goals_->item(i, kReached)
            ->setText(Number(result.value.measured[at] / FactorOfGoal(i)) +
                      (result.value.met[at] ? QString() : DesktopWorkspace::tr(", missed")));
    }
    note_->setText(result.value.AllMet() ? DesktopWorkspace::tr("Found after %1 tries.").arg(result.value.tries)
                                         : DesktopWorkspace::tr("Not every goal can be met within these limits. These sizes come closest."));
    found_ = result.value;
    useButton_->setEnabled(true);
}

void GoalWindow::OnUse() {
    const auto search = Read();
    const auto done = document::UseSizes(workspace_.session_, search.sizes, found_->sizes);
    if (!done.ok) {
        note_->setText(QString::fromStdString(done.error));
        return;
    }
    emit workspace_.DocumentMutated();
    emit workspace_.StatusMessage(DesktopWorkspace::tr("The model has the new sizes."));
    dialog_.accept();
}

void DesktopWorkspace::OnFindSizes() {
    GoalWindow(*this).Run();
}

} // namespace spark3d::ui::desktop
