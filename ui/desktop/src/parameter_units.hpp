#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/length_unit.hpp"

#include <QString>

#include <map>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// Shows and reads the parameters of a document in its unit. The document itself keeps millimeters.
class ParameterUnits {
public:
    explicit ParameterUnits(const document::ICommandSession& session)
        : ParameterUnits(session, document::UnitOf(session)) {}
    /// For parameters of another document than the one that is shown.
    ParameterUnits(const document::ICommandSession& session, document::LengthUnit unit);

    [[nodiscard]] document::LengthUnit Unit() const { return unit_; }
    [[nodiscard]] document::ValueKind KindOf(const std::string& parameter) const;

    /// The text for a formula, such as "1 in" for "25.4".
    [[nodiscard]] QString Shown(const std::string& formula, document::ValueKind kind) const;
    /// The formula for what the user typed. Shown texts can be rounded, so one that still reads like one of `before`
    /// stays that formula.
    [[nodiscard]] std::string FormulaFor(const QString& typed, document::ValueKind kind, const std::vector<std::string>& before = {}) const;

    /// Settings of several parameters, such as those of a button in a form.
    [[nodiscard]] std::vector<document::ParameterInput> Shown(std::vector<document::ParameterInput> settings) const;
    [[nodiscard]] std::vector<document::ParameterInput> FormulasFor(std::vector<document::ParameterInput> typed,
                                                                    const std::vector<document::ParameterInput>& before) const;

    /// A value in the unit, without the unit behind it.
    [[nodiscard]] QString Number(double value, document::ValueKind kind) const;
    /// "mm", "in", "°" or nothing
    [[nodiscard]] QString Symbol(document::ValueKind kind) const;
    [[nodiscard]] QString ValueText(double value, document::ValueKind kind) const;
    /// How much a shown number has to be multiplied by for the document.
    [[nodiscard]] double Factor(document::ValueKind kind) const;

private:
    [[nodiscard]] bool IsInInches(document::ValueKind kind) const {
        return unit_ == document::LengthUnit::Inch && kind == document::ValueKind::Length;
    }

    const document::ICommandSession& session_;
    document::LengthUnit unit_;
    std::map<std::string, document::ValueKind> kinds_; // By the name in small letters
    document::KindOfName kindOf_;
};

} // namespace spark3d::ui::desktop
