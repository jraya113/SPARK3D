#include "study_guide.hpp"

#include "settings.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "wrapped_button.hpp"

#include <QDockWidget>
#include <QEvent>
#include <QLabel>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

const QString kWanted = QStringLiteral("simulation/studyGuide");

QString NameOf(simulation::StudyStepKind kind) { return QStringLiteral("studyStep%1").arg(static_cast<int>(kind)); }

} // namespace

StudyGuide::StudyGuide(DesktopWorkspace& workspace) : QWidget(&workspace), wanted_(Settings().value(kWanted, true).toBool()) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    answer_ = new QLabel(this);
    answer_->setObjectName(QStringLiteral("studyAnswer"));
    answer_->setWordWrap(true);
    answer_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(answer_);
    steps_ = new QVBoxLayout;
    steps_->setSpacing(2);
    layout->addLayout(steps_);
    layout->addStretch();
    setMinimumWidth(230);

    dock_ = new QDockWidget(tr("Study Guide"), &workspace);
    dock_->setObjectName(QStringLiteral("studyGuideDock"));
    dock_->setWidget(this);
    dock_->installEventFilter(this);
    workspace.addDockWidget(Qt::RightDockWidgetArea, dock_);
    dock_->hide();
}

void StudyGuide::Show(const std::vector<simulation::StudyStep>& steps, const simulation::StudyAnswer& answer, bool outOfDate) {
    while (auto* item = steps_->takeAt(0)) {
        item->widget()->deleteLater(); // One of them may be reporting its click.
        delete item;
    }
    const auto next = std::ranges::find_if(steps, [](const auto& step) { return !step.done && !step.optional; });
    for (auto step = steps.begin(); step != steps.end(); ++step) {
        const QString text = QString::fromStdString(step->text);
        const QString mark = step->done ? QStringLiteral("\u2713") : step == next ? QStringLiteral("\u2794") : QStringLiteral("\u25CB");
        auto* line = new WrappedButton(mark, text, step == next, this);
        line->setObjectName(NameOf(step->kind));
        line->setAccessibleName(step->done ? tr("Done: %1").arg(text) : step == next ? tr("Next: %1").arg(text) : text);
        connect(line, &QToolButton::clicked, this, [this, kind = step->kind]() { emit StepPicked(kind); });
        steps_->addWidget(line);
    }
    QStringList sentences;
    for (const auto& sentence : answer.sentences) {
        sentences << QString::fromStdString(sentence);
    }
    if (outOfDate && !sentences.isEmpty()) {
        sentences.prepend(tr("From before the last change:"));
    }
    answer_->setText(sentences.join(QLatin1Char(' ')));
    answer_->setVisible(!sentences.isEmpty());
    answer_->setProperty("bad", answer.verdict == simulation::Verdict::Bad && !outOfDate);
    answer_->style()->unpolish(answer_);
    answer_->style()->polish(answer_);
}

void StudyGuide::SetTabOpen(bool open) {
    open_ = open;
    dock_->setVisible(open_ && wanted_);
}

void StudyGuide::SetWanted(bool wanted) {
    if (wanted_ != wanted) {
        wanted_ = wanted;
        Settings().setValue(kWanted, wanted);
        emit WantedChanged(wanted);
    }
    dock_->setVisible(open_ && wanted_);
}

bool StudyGuide::eventFilter(QObject* watched, QEvent* event) {
    if (watched == dock_ && event->type() == QEvent::Close && open_) {
        SetWanted(false); // With the cross in its corner
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace spark3d::ui::desktop
