#pragma once

#include <QLocale>
#include <QString>

#include <string>

// How the windows of an aircraft write its numbers.
namespace spark3d::ui::desktop::aircraft_texts {

inline QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

inline QString Number(double value, int decimals, const QString& unit) {
    return QLocale().toString(value, 'f', decimals) + (unit.isEmpty() || unit == QStringLiteral("%") ? QString() : QStringLiteral(" ")) + unit;
}

inline QString Mass(double kg) {
    return kg < 1.0 ? Number(1000.0 * kg, 0, QStringLiteral("g")) : Number(kg, 2, QStringLiteral("kg"));
}

} // namespace spark3d::ui::desktop::aircraft_texts
