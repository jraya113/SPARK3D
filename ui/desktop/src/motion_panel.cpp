#include "motion_panel.hpp"

#include "ribbon_builder.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::desktop {

using Kind = MotionRow::Kind;

namespace {

constexpr int kKind = Qt::UserRole;
constexpr int kStudy = Qt::UserRole + 1;
constexpr int kDriver = Qt::UserRole + 2;
constexpr int kJoint = Qt::UserRole + 3;
constexpr int kTicksPerSecond = 1000;
constexpr int kFrameMs = 16;

QString TextOf(const motion::Driver& d) {
    const QLocale locale;
    const auto number = [&](double value) { return locale.toString(value, 'g', 5); };
    QString value;
    switch (d.kind) {
    case motion::Driver::Kind::Motor:
        value = number(d.value) + (d.drive == motion::Motor::Drive::Speed    ? (d.slides ? QStringLiteral(" mm/s") : QStringLiteral(" rpm"))
                                   : d.drive == motion::Motor::Drive::Effort ? (d.slides ? QStringLiteral(" N") : QStringLiteral(" N·m"))
                                                                             : (d.slides ? QStringLiteral(" mm") : QStringLiteral("°")));
        break;
    case motion::Driver::Kind::Spring: value = number(d.newtonPerMm) + QStringLiteral(" N/mm"); break;
    case motion::Driver::Kind::Force: value = number(d.value) + QStringLiteral(" N"); break;
    }
    return QStringLiteral("%1 (%2)").arg(QString::fromStdString(d.name), value);
}

} // namespace

MotionPanel::MotionPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("motionPanel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* bar = new QHBoxLayout;
    const auto add = [&](const char* name, const QString& tip, const char* icon) {
        auto* button = new QToolButton(this);
        button->setObjectName(QString::fromLatin1(name));
        button->setToolTip(tip);
        button->setAutoRaise(true);
        SetThemedIcon(button, QString::fromLatin1(icon), 20);
        bar->addWidget(button);
        return button;
    };
    edit_ = add("motionEdit", tr("Edit"), "edit-feature");
    copy_ = add("motionCopy", tr("Copy this study"), "copy-object");
    remove_ = add("motionDelete", tr("Delete"), "delete");
    bar->addStretch();
    layout->addLayout(bar);
    BuildTree();
    steps_ = new QLabel(this);
    steps_->setObjectName(QStringLiteral("motionSteps"));
    steps_->setWordWrap(true);
    layout->addWidget(steps_);
    answer_ = new QLabel(this);
    answer_->setObjectName(QStringLiteral("motionAnswer"));
    answer_->setWordWrap(true);
    answer_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(answer_);
    BuildPlayer();
    connect(edit_, &QToolButton::clicked, this, [this]() { emit EditWanted(Current()); });
    connect(copy_, &QToolButton::clicked, this, [this]() { emit CopyWanted(Current()); });
    connect(remove_, &QToolButton::clicked, this, [this]() { emit DeleteWanted(Current()); });
    UpdateButtons();
}

void MotionPanel::BuildTree() {
    empty_ = new QLabel(tr("No motion studies yet. Choose New Study in the ribbon."), this);
    empty_->setObjectName(QStringLiteral("motionEmpty"));
    empty_->setWordWrap(true);
    layout()->addWidget(empty_);
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("motionTree"));
    tree_->setHeaderHidden(true);
    tree_->setExpandsOnDoubleClick(false);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    static_cast<QVBoxLayout*>(layout())->addWidget(tree_, 1);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](const QTreeWidgetItem* item) { emit EditWanted(RowOf(item)); });
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, &MotionPanel::ShowMenu);
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this]() {
        UpdateButtons();
        emit Selected();
    });
    connect(tree_, &QTreeWidget::itemChanged, this, [this](const QTreeWidgetItem* item) {
        const auto row = RowOf(item);
        if (row.kind != Kind::Joint && row.kind != Kind::Driver) {
            return;
        }
        // The model changes, which fills the tree again, so it comes after the click. The item may be gone by then.
        const bool isActive = item->checkState(0) == Qt::Checked;
        QMetaObject::invokeMethod(this, [this, row, isActive]() { emit ActiveChanged(row, isActive); }, Qt::QueuedConnection);
    });
    auto* key = new QShortcut(QKeySequence::Delete, tree_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(key, &QShortcut::activated, this, [this]() {
        if (remove_->isEnabled()) {
            emit DeleteWanted(Current());
        }
    });
}

void MotionPanel::BuildPlayer() {
    player_ = new QWidget(this);
    player_->setObjectName(QStringLiteral("motionPlayer"));
    auto* all = new QVBoxLayout(player_);
    all->setContentsMargins(0, 0, 0, 0);
    auto* bar = new QHBoxLayout;
    const auto button = [&](const char* name, const char* icon, const QString& tip) {
        auto* made = new QToolButton(player_);
        made->setObjectName(QString::fromLatin1(name));
        made->setToolTip(tip);
        SetThemedIcon(made, QString::fromLatin1(icon), 20);
        bar->addWidget(made);
        return made;
    };
    auto* start = button("motionToStart", "drive-start", tr("Back to the beginning"));
    play_ = button("motionPlay", "play", tr("Play or pause"));
    play_->setCheckable(true);
    repeat_ = button("motionRepeat", "drive-reverse", tr("Play again and again"));
    repeat_->setCheckable(true);
    pace_ = new QComboBox(player_);
    pace_->setObjectName(QStringLiteral("motionPace"));
    pace_->setToolTip(tr("How fast it is shown"));
    pace_->addItem(tr("Real time"), 1.0);
    pace_->addItem(tr("Half as fast"), 0.5);
    pace_->addItem(tr("4 times slower"), 0.25);
    pace_->addItem(tr("10 times slower"), 0.1);
    bar->addWidget(pace_);
    bar->addStretch();
    time_ = new QLabel(player_);
    time_->setObjectName(QStringLiteral("motionTime"));
    bar->addWidget(time_);
    all->addLayout(bar);
    slider_ = new QSlider(Qt::Horizontal, player_);
    slider_->setObjectName(QStringLiteral("motionSlider"));
    all->addWidget(slider_);
    layout()->addWidget(player_);
    player_->hide();

    timer_.setInterval(kFrameMs);
    connect(start, &QToolButton::clicked, this, &MotionPanel::Stop);
    connect(play_, &QToolButton::clicked, this, [this](bool on) { on ? Play() : Pause(); });
    connect(slider_, &QSlider::valueChanged, this, [this](int value) {
        Pause();
        GoTo(static_cast<double>(value) / kTicksPerSecond);
    });
    connect(&timer_, &QTimer::timeout, this, [this]() {
        const double next = now_ + 1.0e-3 * static_cast<double>(clock_.restart()) * pace_->currentData().toDouble();
        if (next < length_) {
            GoTo(next);
        } else if (repeat_->isChecked()) {
            GoTo(0.0);
        } else {
            GoTo(length_);
            Pause();
        }
    });
}

void MotionPanel::SetLength(double seconds) {
    Pause();
    length_ = seconds;
    now_ = 0.0;
    {
        const QSignalBlocker quiet(slider_);
        slider_->setRange(0, static_cast<int>(seconds * kTicksPerSecond));
        slider_->setValue(0);
    }
    time_->setText(tr("%1 s").arg(QLocale().toString(0.0, 'f', 2)));
    player_->setVisible(seconds > 0.0);
}

void MotionPanel::Play() {
    if (length_ <= 0.0) {
        return;
    }
    if (now_ >= length_) {
        GoTo(0.0);
    }
    play_->setChecked(true);
    clock_.start();
    timer_.start();
}

void MotionPanel::Pause() {
    timer_.stop();
    play_->setChecked(false);
}

void MotionPanel::Stop() {
    Pause();
    if (now_ != 0.0) {
        GoTo(0.0);
    }
}

void MotionPanel::GoTo(double seconds) {
    now_ = std::clamp(seconds, 0.0, length_);
    {
        const QSignalBlocker quiet(slider_);
        slider_->setValue(static_cast<int>(now_ * kTicksPerSecond));
    }
    time_->setText(tr("%1 s").arg(QLocale().toString(now_, 'f', 2)));
    emit MomentShown(now_);
}

MotionRow MotionPanel::RowOf(const QTreeWidgetItem* item) {
    if (!item) {
        return {};
    }
    return {static_cast<Kind>(item->data(0, kKind).toInt()), item->data(0, kStudy).toInt(), item->data(0, kDriver).toInt(),
            item->data(0, kJoint).toString().toStdString()};
}

QTreeWidgetItem* MotionPanel::AddRow(QTreeWidgetItem* parent, const QString& text, const MotionRow& row) {
    auto* item = new QTreeWidgetItem(parent, {text});
    item->setData(0, kKind, static_cast<int>(row.kind));
    item->setData(0, kStudy, row.study);
    item->setData(0, kDriver, row.driver);
    item->setData(0, kJoint, QString::fromStdString(row.joint));
    item->setToolTip(0, text);
    return item;
}

void MotionPanel::Show(const motion::MotionBook& book, const std::vector<Joint>& joints) {
    const auto before = RowOf(tree_->currentItem());
    {
        const QSignalBlocker quiet(tree_);
        tree_->clear();
        for (const auto& study : book.studies) {
            auto* top = AddRow(tree_->invisibleRootItem(), QString::fromStdString(study.name), {Kind::Study, study.id, 0, {}});
            auto* held = AddRow(top, tr("Joints and Constraints"), {Kind::Joints, study.id, 0, {}});
            for (const auto& joint : joints) {
                const bool isReleased = std::find(study.released.begin(), study.released.end(), joint.id) != study.released.end();
                auto* item = AddRow(held, joint.name, {Kind::Joint, study.id, 0, joint.id});
                item->setCheckState(0, isReleased ? Qt::Unchecked : Qt::Checked);
                item->setToolTip(0, isReleased ? tr("%1 only says where the parts are at the beginning").arg(joint.name) : tr("%1 holds during the motion").arg(joint.name));
            }
            auto* loads = AddRow(top, tr("Motors and Loads"), {Kind::Drivers, study.id, 0, {}});
            for (const auto& driver : study.drivers) {
                auto* item = AddRow(loads, TextOf(driver), {Kind::Driver, study.id, driver.id, {}});
                item->setCheckState(0, driver.active ? Qt::Checked : Qt::Unchecked);
            }
            top->setExpanded(true);
            loads->setExpanded(true);
        }
        Select(before);
    }
    empty_->setVisible(book.studies.empty());
    tree_->setVisible(!book.studies.empty());
    UpdateButtons();
}

void MotionPanel::ShowSteps(const std::vector<std::pair<bool, QString>>& steps) {
    QStringList lines;
    for (const auto& [isDone, text] : steps) {
        lines << (isDone ? QStringLiteral("✓ ") : QStringLiteral("○ ")) + text;
    }
    steps_->setText(lines.join(QLatin1Char('\n')));
    steps_->setVisible(!lines.isEmpty());
}

void MotionPanel::ShowAnswer(const QString& text, bool isProblem) {
    answer_->setText(isProblem ? QStringLiteral("⚠ ") + text : text);
    answer_->setVisible(!text.isEmpty());
}

MotionRow MotionPanel::Current() const {
    if (tree_->currentItem()) {
        return RowOf(tree_->currentItem());
    }
    return tree_->topLevelItemCount() > 0 ? RowOf(tree_->topLevelItem(tree_->topLevelItemCount() - 1)) : MotionRow{};
}

void MotionPanel::Select(const MotionRow& row) {
    for (QTreeWidgetItemIterator at(tree_); *at; ++at) {
        if (RowOf(*at) == row) {
            tree_->setCurrentItem(*at);
            return;
        }
    }
}

void MotionPanel::ShowMenu(const QPoint& at) {
    const auto row = RowOf(tree_->itemAt(at));
    if (row.kind != Kind::Study && row.kind != Kind::Driver) {
        return;
    }
    QMenu menu(this);
    connect(menu.addAction(tr("Edit")), &QAction::triggered, this, [this, row]() { emit EditWanted(row); });
    if (row.kind == Kind::Study) {
        connect(menu.addAction(tr("Copy")), &QAction::triggered, this, [this, row]() { emit CopyWanted(row); });
    }
    connect(menu.addAction(tr("Delete")), &QAction::triggered, this, [this, row]() { emit DeleteWanted(row); });
    menu.exec(tree_->viewport()->mapToGlobal(at));
}

void MotionPanel::UpdateButtons() {
    const auto row = Current();
    edit_->setEnabled(row.kind == Kind::Study || row.kind == Kind::Driver);
    copy_->setEnabled(row.kind != Kind::None);
    remove_->setEnabled(row.kind == Kind::Study || row.kind == Kind::Driver);
}

} // namespace spark3d::ui::desktop
