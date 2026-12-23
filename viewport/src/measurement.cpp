#include "spark3d/viewport/measurement.hpp"

#include <QCoreApplication>
#include <QLocale>

#include <algorithm>
#include <cmath>

namespace spark3d::viewport {

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("Measurement", text);
}

QString Angle(double degrees) {
    return Tr("%1°").arg(NumberText(degrees, 2));
}

std::optional<kernel::MeasuredItem> ItemOf(const document::ICommandSession& session, const SelectionInfo& item) {
    using Kind = kernel::MeasuredItem::Kind;
    const auto shape = session.GetBodyShape(item.bodyId);
    if (!shape || item.kind == SelectionKind::None) {
        return std::nullopt;
    }
    if (item.kind == SelectionKind::Body) {
        return kernel::MeasuredItem{shape.value, Kind::Body, -1};
    }
    const bool face = item.kind == SelectionKind::Face;
    const auto index = face ? session.ResolveFaceIndex(item.bodyId, item.subId)
                            : session.ResolveEdgeIndex(item.bodyId, item.subId);
    if (!index) {
        return std::nullopt;
    }
    return kernel::MeasuredItem{shape.value, face ? Kind::Face : Kind::Edge, *index};
}

} // namespace

QString NumberText(double value, int decimals) {
    const double scale = std::pow(10.0, decimals);
    const double rounded = std::round(value * scale) / scale;
    return QLocale().toString(rounded == 0.0 ? 0.0 : rounded, 'f', QLocale::FloatingPointShortest); // No "-0"
}

QString LengthText(double mm, document::LengthUnit unit, int decimals) {
    return NumberText(mm / document::MillimetersIn(unit), document::DecimalsFor(mm, unit, decimals)) + QLatin1Char(' ') +
           QLatin1String(document::SymbolOf(unit));
}

QString AreaText(double mm2, document::LengthUnit unit, int decimals) {
    const double scale = document::MillimetersIn(unit);
    return NumberText(mm2 / (scale * scale), unit == document::LengthUnit::Inch ? decimals + 2 : decimals) +
           QLatin1Char(' ') + QLatin1String(document::SymbolOf(unit)) + QStringLiteral("²");
}

QString VolumeText(double mm3, document::LengthUnit unit, int decimals) {
    const double scale = document::MillimetersIn(unit);
    return NumberText(mm3 / (scale * scale * scale), unit == document::LengthUnit::Inch ? decimals + 2 : decimals) +
           QLatin1Char(' ') + QLatin1String(document::SymbolOf(unit)) + QStringLiteral("³");
}

QString SizeText(const std::array<double, 3>& mm, document::LengthUnit unit, int decimals) {
    const auto number = [&](double value) {
        return NumberText(value / document::MillimetersIn(unit), document::DecimalsFor(value, unit, decimals));
    };
    return QStringLiteral("%1 × %2 × %3 %4")
        .arg(number(mm[0]), number(mm[1]), number(mm[2]), QLatin1String(document::SymbolOf(unit)));
}

Measurement Measure(const document::ICommandSession& session, const std::vector<SelectionInfo>& items) {
    Measurement out;
    const auto unit = document::UnitOf(session);
    std::vector<kernel::MeasuredItem> measured;
    for (const auto& item : items) {
        auto found = ItemOf(session, item);
        if (!found) {
            out.error = Tr("This part of the model no longer exists.");
            return out;
        }
        measured.push_back(std::move(*found));
    }
    const auto add = [&out](const char* label, QString value) { out.rows.push_back({Tr(label), std::move(value)}); };
    if (measured.size() == 1) {
        const auto size = kernel::MeasureSize(measured.front());
        if (!size) {
            out.error = QString::fromStdString(size.error);
            return out;
        }
        const auto& s = size.value;
        if (s.length) add(QT_TRANSLATE_NOOP("Measurement", "Length"), LengthText(*s.length, unit));
        if (s.radius) {
            add(QT_TRANSLATE_NOOP("Measurement", "Radius"), LengthText(*s.radius, unit));
            add(QT_TRANSLATE_NOOP("Measurement", "Diameter"), LengthText(2.0 * *s.radius, unit));
        }
        if (s.arcDegrees) add(QT_TRANSLATE_NOOP("Measurement", "Arc angle"), Angle(*s.arcDegrees));
        if (s.area) add(QT_TRANSLATE_NOOP("Measurement", "Area"), AreaText(*s.area, unit));
        if (s.perimeter) add(QT_TRANSLATE_NOOP("Measurement", "Perimeter"), LengthText(*s.perimeter, unit));
        if (s.volume) add(QT_TRANSLATE_NOOP("Measurement", "Volume"), VolumeText(*s.volume, unit));
        if (s.box) {
            add(QT_TRANSLATE_NOOP("Measurement", "Size"),
                SizeText({s.box->SizeX(), s.box->SizeY(), s.box->SizeZ()}, unit));
        }
    } else if (measured.size() == 2) {
        const auto between = kernel::MeasureSeparation(measured.front(), measured.back());
        if (!between) {
            out.error = QString::fromStdString(between.error);
            return out;
        }
        const auto& [distance, from, to, angle, centers] = between.value;
        add(QT_TRANSLATE_NOOP("Measurement", "Distance"), LengthText(distance, unit));
        if (centers) add(QT_TRANSLATE_NOOP("Measurement", "Between centers"), LengthText(*centers, unit));
        if (angle) add(QT_TRANSLATE_NOOP("Measurement", "Angle"), Angle(*angle));
        if (distance > 1.0e-6) {
            add(QT_TRANSLATE_NOOP("Measurement", "Along X, Y, Z"),
                SizeText({std::abs(to.x - from.x), std::abs(to.y - from.y), std::abs(to.z - from.z)}, unit)
                    .replace(QStringLiteral(" ×"), QStringLiteral(",")));
        }
        out.separation = between.value;
    }
    return out;
}

QString ShortSize(const document::ICommandSession& session, const SelectionInfo& item) {
    const auto measured = ItemOf(session, item);
    const auto size = measured ? kernel::MeasureSize(*measured) : kernel::Result<kernel::ItemSize>{};
    if (!size) {
        return {};
    }
    const auto unit = document::UnitOf(session);
    if (size.value.box) {
        const auto& box = *size.value.box;
        return SizeText({box.SizeX(), box.SizeY(), box.SizeZ()}, unit, 1);
    }
    if (size.value.radius) {
        return Tr("R %1").arg(LengthText(*size.value.radius, unit, 2));
    }
    if (size.value.length) {
        return LengthText(*size.value.length, unit, 2);
    }
    return size.value.area ? AreaText(*size.value.area, unit, 1) : QString();
}

} // namespace spark3d::viewport
