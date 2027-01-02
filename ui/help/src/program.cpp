#include "spark3d/ui/help/program.hpp"

#include <utility>

namespace spark3d::ui::help {

namespace {

Program& Current() {
    static Program program = Program::Spark3d;
    return program;
}

ProgramFacts& Facts() {
    static ProgramFacts facts;
    return facts;
}

} // namespace

void SetProgram(Program program) { Current() = program; }

void SetProgram(ProgramFacts facts) {
    Facts() = std::move(facts);
    Current() = Program::Other;
}

Program CurrentProgram() { return Current(); }

const ProgramFacts& CurrentFacts() { return Facts(); }

QString ProgramName() {
    switch (Current()) {
    case Program::SparkVault: return QStringLiteral("Spark Vault");
    case Program::Other: return Facts().name;
    case Program::Spark3d: break;
    }
    return QStringLiteral("Spark Designer");
}

} // namespace spark3d::ui::help
