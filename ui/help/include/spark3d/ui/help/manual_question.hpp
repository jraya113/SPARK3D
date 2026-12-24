#pragma once

#include <QList>
#include <QString>

namespace spark3d::ui::help {

struct Topic;

/// What the manual says to a question.
struct ManualAnswer {
    const Topic* topic = nullptr; // Null when nothing fits
    QList<const Topic*> others;   // Other sections that fit, the best one first
    bool openManual = false;      // "Open the manual" or "show me that in the manual"
};

/// Finds the section of the manual for a spoken or typed question. Works by the words in it,
/// without a language model and without the internet, so the same question always has the same answer.
/// `about` is the id of the command that the person was looking at, for "how do I use this?".
[[nodiscard]] ManualAnswer AnswerQuestion(const QString& question, const QString& about = {});

} // namespace spark3d::ui::help
