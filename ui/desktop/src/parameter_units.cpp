#include "parameter_units.hpp"

#include "spark3d/document/parameter_notes.hpp"

#include <QLocale>

namespace spark3d::ui::desktop {

using document::LengthUnit;
using document::ValueKind;

ParameterUnits::ParameterUnits(const document::ICommandSession& session, LengthUnit unit)
    : session_(session),
      unit_(unit) {
    for (const auto& [name, kind] : document::KindsOfParameters(session)) {
        kinds_[QString::fromStdString(name).toLower().toStdString()] = kind;
    }
}

ValueKind ParameterUnits::KindOf(const std::string& parameter) const {
    const auto found = kinds_.find(QString::fromStdString(parameter).toLower().toStdString());
    return found == kinds_.end() ? ValueKind::Length : found->second;
}

QString ParameterUnits::Shown(const std::string& formula, ValueKind kind) const {
    const QString plain = QString::fromStdString(formula);
    if (kind != ValueKind::Length) {
        return plain;
    }
    const auto kindOf = [this](std::string_view name) { return KindOf(std::string(name)); };
    if (const auto shown = document::ShownFormula(formula, unit_, kindOf)) {
        return QString::fromStdString(*shown);
    }
    const auto value = unit_ == LengthUnit::Inch ? session_.EvaluateFormula(formula) : kernel::Result<double>::Failure({});
    return value ? ValueText(value.value, kind) : plain;
}

std::string ParameterUnits::FormulaFor(const QString& typed, ValueKind kind, const std::vector<std::string>& before) const {
    const std::string text = typed.trimmed().toStdString();
    for (const auto& formula : before) {
        if (Shown(formula, kind) == typed.trimmed()) {
            return formula;
        }
    }
    const auto kindOf = [this](std::string_view name) { return KindOf(std::string(name)); };
    const auto length = document::ParseLength(text, kind == ValueKind::Length ? unit_ : LengthUnit::Millimeter, kindOf);
    if (!length) {
        return text;
    }
    if (IsInInches(kind) && !length->isLinked) {
        // Just a number, so it is kept as one.
        if (const auto value = session_.EvaluateFormula(length->formula)) {
            return QString::number(value.value, 'g', QLocale::FloatingPointShortest).toStdString();
        }
    }
    return length->hasUnits || IsInInches(kind) ? length->formula : text;
}

std::vector<document::ParameterInput> ParameterUnits::Shown(std::vector<document::ParameterInput> settings) const {
    for (auto& setting : settings) {
        setting.expression = Shown(setting.expression, KindOf(setting.name)).toStdString();
    }
    return settings;
}

std::vector<document::ParameterInput> ParameterUnits::FormulasFor(std::vector<document::ParameterInput> typed,
                                                                  const std::vector<document::ParameterInput>& before) const {
    for (auto& setting : typed) {
        std::vector<std::string> same;
        for (const auto& old : before) {
            if (old.name == setting.name) {
                same.push_back(old.expression);
            }
        }
        setting.expression = FormulaFor(QString::fromStdString(setting.expression), KindOf(setting.name), same);
    }
    return typed;
}

QString ParameterUnits::Number(double value, ValueKind kind) const {
    if (!IsInInches(kind)) {
        return QString::number(value, 'g', 8);
    }
    QString text = QString::number(value / document::MillimetersIn(unit_), 'f', document::DecimalsFor(value, unit_));
    while (text.contains(QLatin1Char('.')) && (text.endsWith(QLatin1Char('0')) || text.endsWith(QLatin1Char('.')))) {
        text.chop(1);
    }
    return text;
}

QString ParameterUnits::Symbol(ValueKind kind) const {
    switch (kind) {
    case ValueKind::Length: return QString::fromLatin1(document::SymbolOf(unit_));
    case ValueKind::Angle: return QStringLiteral("°");
    case ValueKind::Number: break;
    }
    return {};
}

QString ParameterUnits::ValueText(double value, ValueKind kind) const {
    return Number(value, kind) + (kind == ValueKind::Length ? QStringLiteral(" ") : QString()) + Symbol(kind);
}

double ParameterUnits::Factor(ValueKind kind) const {
    return IsInInches(kind) ? document::MillimetersIn(unit_) : 1.0;
}

} // namespace spark3d::ui::desktop
