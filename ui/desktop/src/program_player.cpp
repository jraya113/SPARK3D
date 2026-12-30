#include "program_player.hpp"

#include "ribbon_builder.hpp"
#include "theme.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kSliderSteps = 2000;
constexpr double kPlaySeconds = 20.0; // For a whole program
constexpr int kPauseMs = 15;          // Between pictures, for the rest of the window
constexpr double kLeastWay = 15.0;     // Seconds of a milling program to draw before and after the tool
constexpr double kPartOfWay = 0.01;   // Or this part of it
constexpr double kWallFrom = 0.4;     // Higher steps of the block get a wall

/// "1 h 05 min", "3 min 20 s"
QString TimeText(double seconds) {
    const auto whole = static_cast<int>(seconds + 0.5);
    if (whole >= 3600) {
        return ProgramPlayer::tr("%1 h %2 min").arg(whole / 3600).arg(whole % 3600 / 60, 2, 10, QLatin1Char('0'));
    }
    return ProgramPlayer::tr("%1 min %2 s").arg(whole / 60).arg(whole % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

ProgramPlayer::ProgramPlayer(std::vector<WatchedPrograms> programs, MachiningView* view, QWidget* parent)
    : QWidget(parent), programs_(std::move(programs)), view_(view) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* choice = new QComboBox(this);
    choice->setObjectName(QStringLiteral("camProgram"));
    for (const auto& each : programs_) {
        choice->addItem(each.title);
    }
    choice->setVisible(programs_.size() > 1);
    layout->addWidget(choice);
    auto* bar = new QHBoxLayout;
    play_ = new QToolButton(this);
    play_->setObjectName(QStringLiteral("camPlay"));
    play_->setToolTip(tr("Play"));
    play_->setCheckable(true);
    SetThemedIcon(play_, QStringLiteral("play"), 20);
    slider_ = new QSlider(Qt::Horizontal, this);
    slider_->setObjectName(QStringLiteral("camSlider"));
    slider_->setRange(0, kSliderSteps);
    bar->addWidget(play_);
    bar->addWidget(slider_, 1);
    layout->addLayout(bar);
    where_ = new QLabel(this);
    where_->setObjectName(QStringLiteral("camWhere"));
    where_->setWordWrap(true);
    layout->addWidget(where_);
    paths_ = new QCheckBox(tr("Show the way of the tool"), this);
    paths_->setObjectName(QStringLiteral("camPaths"));
    layout->addWidget(paths_);
    issues_ = new QListWidget(this);
    issues_->setObjectName(QStringLiteral("camIssues"));
    issues_->setWordWrap(true);
    issues_->setMinimumHeight(90);
    issues_->setToolTip(tr("Click a fault to see where it happens"));
    layout->addWidget(issues_);

    timer_.setSingleShot(true); // Each picture asks for the next one, because a large block takes its time.
    connect(&timer_, &QTimer::timeout, this, &ProgramPlayer::Step);
    connect(play_, &QToolButton::toggled, this, &ProgramPlayer::Play);
    connect(choice, &QComboBox::currentIndexChanged, this, &ProgramPlayer::Choose);
    connect(slider_, &QSlider::valueChanged, this, [this]() { ShowAt(Seconds()); });
    connect(slider_, &QSlider::sliderPressed, this, [this]() { play_->setChecked(false); });
    connect(paths_, &QCheckBox::toggled, this, [this]() { ShowAt(Seconds()); });
    connect(issues_, &QListWidget::currentRowChanged, this, &ProgramPlayer::GoToIssue);
    paths_->setChecked(!Now().block);
    Choose(0);
}

double ProgramPlayer::Seconds() const {
    return Now().times->Seconds() * slider_->value() / kSliderSteps;
}

void ProgramPlayer::Choose(int index) {
    play_->setChecked(false);
    current_ = static_cast<std::size_t>(std::max(0, index));
    ShowIssues();
    {
        const QSignalBlocker quiet(slider_);
        slider_->setValue(kSliderSteps); // The finished part first
    }
    if (view_) {
        view_->Mark(std::nullopt);
        const auto& grid = Now().before.grid;
        double low = 0.0;
        double high = 0.0;
        if (!Now().before.top.empty()) {
            low = *std::min_element(Now().before.bottom.begin(), Now().before.bottom.end());
            high = *std::max_element(Now().before.top.begin(), Now().before.top.end());
        }
        view_->LookAt({{grid.left, grid.front, low}, {grid.left + grid.columns * grid.stepX, grid.front + grid.rows * grid.stepY, high}});
    }
    ShowAt(Seconds());
}

void ProgramPlayer::ShowIssues() {
    const QSignalBlocker quiet(issues_);
    issues_->clear();
    rows_.clear();
    const auto fileOf = [this](std::size_t at) { return Now().fileOfIssue.empty() ? 0 : Now().fileOfIssue[at]; };
    const auto& all = Now().issues;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const auto isSame = [&](std::size_t other) { return all[other].message == all[i].message && fileOf(other) == fileOf(i); };
        if (std::any_of(rows_.begin(), rows_.end(), isSame)) {
            continue; // One fault often comes in many lines. The first one is enough to find it.
        }
        rows_.push_back(i);
        bool isAlone = true;
        for (std::size_t other = i + 1; other < all.size() && isAlone; ++other) {
            isAlone = !isSame(other);
        }
        const QString text = QString::fromStdString(all[i].message);
        const QString line = isAlone ? tr("Line %1: %2") : tr("Line %1 and others: %2");
        auto* item = new QListWidgetItem(all[i].line > 0 ? line.arg(all[i].line).arg(text) : text, issues_);
        if (all[i].blocks) {
            item->setForeground(CurrentTheme().error);
        }
        QFont font = item->font();
        font.setBold(all[i].blocks);
        item->setFont(font);
    }
    issues_->setVisible(!Now().issues.empty());
}

void ProgramPlayer::GoToIssue(int row) {
    if (row < 0) {
        return;
    }
    play_->setChecked(false);
    const auto at = rows_[static_cast<std::size_t>(row)];
    const auto& issue = Now().issues[at];
    const auto file = Now().fileOfIssue.empty() ? 0 : Now().fileOfIssue[at];
    if (view_) {
        view_->Mark(issue.hasPlace ? std::optional(issue.at) : std::nullopt);
    }
    const double all = Now().times->Seconds();
    if (all > 0.0 && issue.line > 0) {
        slider_->setValue(static_cast<int>(kSliderSteps * Now().times->TimeOf(static_cast<std::size_t>(file), issue.line) / all + 0.999));
    }
}

void ProgramPlayer::Play(bool on) {
    if (!on) {
        timer_.stop();
        return;
    }
    if (slider_->value() == kSliderSteps) {
        slider_->setValue(0);
    }
    since_.start();
    timer_.start(kPauseMs);
}

void ProgramPlayer::Step() {
    const int next = slider_->value() + std::max(1, static_cast<int>(static_cast<double>(since_.restart()) / 1000.0 / kPlaySeconds * kSliderSteps));
    slider_->setValue(std::min(next, kSliderSteps));
    if (next >= kSliderSteps) {
        play_->setChecked(false);
    } else if (play_->isChecked()) {
        timer_.start(kPauseMs);
    }
}

void ProgramPlayer::ShowAt(double seconds) {
    const auto& now = Now();
    const double all = now.times->Seconds();
    const auto place = now.times->At(seconds);
    QString text = tr("%1 of %2").arg(TimeText(seconds), TimeText(all));
    if (place.line > 0 && place.file < now.files.size()) {
        text += tr(", line %1 of %2").arg(place.line).arg(QString::fromStdString(now.files[place.file].name));
    }
    where_->setText(text);
    if (!view_) {
        return;
    }
    const auto tool = std::find_if(now.tools.begin(), now.tools.end(), [&](const auto& each) { return each.number == place.tool; });
    const bool showsTool = now.block && tool != now.tools.end() && seconds < all;
    view_->Show(machining::MeshOf(now.block ? now.block->At(seconds) : now.before, kWallFrom), showsTool ? std::optional(*tool) : std::nullopt, place.tip);
    if (paths_->isChecked()) {
        // The whole way of a milling program would hide the block
        const double around = now.block ? std::max(kLeastWay, all * kPartOfWay) : all;
        view_->ShowPaths(now.times->Cuts(std::max(seconds - around, 0.0), seconds), now.times->Cuts(seconds, std::min(seconds + around, all)));
    } else {
        view_->ShowPaths({}, {});
    }
}

} // namespace spark3d::ui::desktop
