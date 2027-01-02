#pragma once

#include <QString>

#include <functional>

namespace spark3d::ui::help {

/// The programs that have a manual and an About window. They share this library.
enum class Program { Spark3d,
                     SparkVault,
                     Other }; // From another repository, such as Spark Build

/// What a program from another repository says about itself.
struct ProgramFacts {
    QString name;
    /// The file with its manual, such as ":/spark_build/manual.md". A line "{include id id}" takes sections from the
    /// manual of SPARK3D, and "{chapter id -other}" one with everything below it, but without the section
    /// "other". Pictures are in ":/spark3d/ui/help/images".
    QString manual;
    QString sourceCode; // The address
    QString authors;    // For the copyright, such as "the Spark Build authors"
    QString version;
    QString created; // A date, with the commit
    /// Puts the name of this program into a text of SPARK3D's manual, where that is right. May be empty.
    std::function<QString(const QString&)> wording;
    QString madeFrom; // Markdown for the About window, before the list of software. May be empty.
};

/// Says which one is running. SPARK3D, until something else is set.
void SetProgram(Program program);
/// For a program of another repository. Set it before the manual opens for the first time.
void SetProgram(ProgramFacts facts);
[[nodiscard]] Program CurrentProgram();
[[nodiscard]] const ProgramFacts& CurrentFacts();
[[nodiscard]] QString ProgramName();

} // namespace spark3d::ui::help
