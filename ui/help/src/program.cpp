#include "spark3d/ui/help/program.hpp"

namespace spark3d::ui::help {

namespace {

Program& Current() {
    static Program program = Program::Spark3d;
    return program;
}

} // namespace

void SetProgram(Program program) { Current() = program; }

Program CurrentProgram() { return Current(); }

QString ProgramName() { return Current() == Program::SparkVault ? QStringLiteral("Spark Vault") : QStringLiteral("Spark Designer"); }

} // namespace spark3d::ui::help
