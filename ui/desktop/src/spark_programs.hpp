#pragma once

#include <QString>
#include <QStringList>

#include <vector>

/// The other programs of the family, which open the files of this one or of a vault.
namespace spark3d::ui::programs {

enum class Program {
    Spark3d,
    SparkBuild, // Buildings, from the project of the same name
    Instructor // The program for work instructions, see spark3d/package/instruction_program.hpp
};

[[nodiscard]] QString NameOf(Program program);

/// The programs that open this file, the one that it belongs to first. Looks into the file where its name does not say
/// what it is. Empty for files that none opens.
[[nodiscard]] std::vector<Program> ProgramsFor(const QString& file);

/// The names of the program's file, without the folder. The first one that is there counts.
[[nodiscard]] QStringList FileNamesOf(Program program);

/// Where the program is on this computer, or empty. First the place that the user chose, then beside this program, then
/// where its setup put it, then the folders for programs.
[[nodiscard]] QString FindProgram(Program program);
/// Remembers where the user found it. An empty path forgets that.
void RememberProgram(Program program, const QString& path);

/// The program in a command as Windows keeps it for file types, such as "C:\Programs\SPARK3D.exe" "%1".
[[nodiscard]] QString ProgramInCommand(const QString& command);

/// Opens the file in the open window of that program, or starts the program with it. Returns whether that worked.
[[nodiscard]] bool StartProgram(const QString& program, const QString& file);

} // namespace spark3d::ui::programs
