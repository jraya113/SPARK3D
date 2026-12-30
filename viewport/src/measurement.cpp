#include "spark3d/viewport/measurement.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <QStringList>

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

/// "Length 40 mm"
QString Named(const char* label, const QString& value) {
    return QStringLiteral("%1 %2").arg(Tr(label), value);
}

QStringList SizesOf(const kernel::ItemSize& size, document::LengthUnit unit) {
    QStringList out;
    if (size.length) out << Named("Length", LengthText(*size.length, unit));
    if (size.area) out << Named("Area", AreaText(*size.area, unit));
    if (size.radius) {
        out << Named("Radius", LengthText(*size.radius, unit)) << Named("Diameter", LengthText(2.0 * *size.radius, unit));
    }
    if (size.position) {
        out << Named("X, Y, Z", SizeText({size.position->x, size.position->y, size.position->z}, unit).replace(QStringLiteral(" ×"), QStringLiteral(",")));
    }
    return out;
}

QStringList SizesBetween(const kernel::Separation& between, document::LengthUnit unit) {
    QStringList out{Named("Distance", LengthText(between.distance, unit))};
    if (between.centerDistance && std::abs(*between.centerDistance - between.distance) > 1.0e-6) {
        out << Named("Between centers", LengthText(*between.centerDistance, unit));
    }
    if (between.angleDegrees) {
        out << Named("Angle", Angle(*between.angleDegrees));
    }
    return out;
}

/// The total length of edges or the total area of faces.
QString TotalOf(const std::vector<kernel::MeasuredItem>& items, document::LengthUnit unit) {
    const auto kind = items.front().kind;
    const bool faces = kind == kernel::MeasuredItem::Kind::Face;
    if (!faces && kind != kernel::MeasuredItem::Kind::Edge) {
        return {};
    }
    double total = 0.0;
    for (const auto& item : items) {
        const auto size = item.kind == kind ? kernel::MeasureSize(item) : kernel::Result<kernel::ItemSize>{};
        const auto value = !size ? std::nullopt : faces ? size.value.area : size.value.length;
        if (!value) {
            return {};
        }
        total += *value;
    }
    return faces ? Tr("%1 faces, total area %2").arg(items.size()).arg(AreaText(total, unit))
                 : Tr("%1 edges, total length %2").arg(items.size()).arg(LengthText(total, unit));
}

} // namespace

std::optional<kernel::MeasuredItem> ItemOf(const document::ICommandSession& session, const SelectionInfo& item) {
    using Kind = kernel::MeasuredItem::Kind;
    const auto shape = session.GetBodyShape(item.bodyId);
    if (!shape || item.kind == SelectionKind::None) {
        return std::nullopt;
    }
    if (item.kind == SelectionKind::Body) {
        return kernel::MeasuredItem{shape.value, Kind::Body, -1};
    }
    if (item.kind == SelectionKind::Vertex) {
        return kernel::MeasuredItem{shape.value, Kind::Vertex, item.occtIndex};
    }
    const bool face = item.kind == SelectionKind::Face;
    const auto index = face ? session.ResolveFaceIndex(item.bodyId, item.subId)
                            : session.ResolveEdgeIndex(item.bodyId, item.subId);
    if (!index) {
        return std::nullopt;
    }
    return kernel::MeasuredItem{shape.value, face ? Kind::Face : Kind::Edge, *index};
}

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

QString QuantityText(Measurement::Quantity quantity, double number, document::LengthUnit unit) {
    switch (quantity) {
    case Measurement::Quantity::Length: return LengthText(number, unit);
    case Measurement::Quantity::Area: return AreaText(number, unit);
    case Measurement::Quantity::Volume: return VolumeText(number, unit);
    case Measurement::Quantity::Angle: return Angle(number);
    case Measurement::Quantity::None: break;
    }
    return {};
}

std::optional<double> ValueOf(const document::ICommandSession& session, const std::vector<SelectionInfo>& items, ValueKind kind) {
    if (items.empty() || items.size() > 2) {
        return std::nullopt;
    }
    const auto first = ItemOf(session, items.front());
    const auto second = ItemOf(session, items.back());
    if (!first || !second) {
        return std::nullopt;
    }
    if (items.size() == 2) {
        const auto between = kernel::MeasureSeparation(*first, *second);
        if (!between) {
            return std::nullopt;
        }
        // The holes or axes are what a drawing measures between, not their nearest walls.
        return kind == ValueKind::Angle ? between.value.angleDegrees
                                        : std::optional(between.value.centerDistance.value_or(between.value.distance));
    }
    const auto size = kernel::MeasureSize(*first);
    if (!size) {
        return std::nullopt;
    }
    if (kind == ValueKind::Angle) {
        return size.value.arcDegrees;
    }
    if (size.value.radius) {
        return kind == ValueKind::Radius ? *size.value.radius : 2.0 * *size.value.radius;
    }
    return size.value.length;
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
    using Quantity = Measurement::Quantity;
    const auto add = [&out](const char* label, QString value) { out.rows.push_back({Tr(label), std::move(value)}); };
    const auto addNumber = [&](const char* label, Quantity quantity, double number) {
        out.rows.push_back({Tr(label), QuantityText(quantity, number, unit), quantity, number});
    };
    if (measured.size() == 1) {
        const auto size = kernel::MeasureSize(measured.front());
        if (!size) {
            out.error = QString::fromStdString(size.error);
            return out;
        }
        const auto& s = size.value;
        if (s.length) addNumber(QT_TRANSLATE_NOOP("Measurement", "Length"), Quantity::Length, *s.length);
        if (s.radius) {
            addNumber(QT_TRANSLATE_NOOP("Measurement", "Radius"), Quantity::Length, *s.radius);
            addNumber(QT_TRANSLATE_NOOP("Measurement", "Diameter"), Quantity::Length, 2.0 * *s.radius);
        }
        if (s.arcDegrees) addNumber(QT_TRANSLATE_NOOP("Measurement", "Arc angle"), Quantity::Angle, *s.arcDegrees);
        if (s.area) addNumber(QT_TRANSLATE_NOOP("Measurement", "Area"), Quantity::Area, *s.area);
        if (s.perimeter) addNumber(QT_TRANSLATE_NOOP("Measurement", "Perimeter"), Quantity::Length, *s.perimeter);
        if (s.volume) addNumber(QT_TRANSLATE_NOOP("Measurement", "Volume"), Quantity::Volume, *s.volume);
        if (s.position) {
            add(QT_TRANSLATE_NOOP("Measurement", "X, Y, Z"),
                SizeText({s.position->x, s.position->y, s.position->z}, unit).replace(QStringLiteral(" ×"), QStringLiteral(",")));
        }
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
        addNumber(QT_TRANSLATE_NOOP("Measurement", "Distance"), Quantity::Length, distance);
        if (centers && std::abs(*centers - distance) > 1.0e-6) {
            addNumber(QT_TRANSLATE_NOOP("Measurement", "Between centers"), Quantity::Length, *centers);
        }
        if (angle) addNumber(QT_TRANSLATE_NOOP("Measurement", "Angle"), Quantity::Angle, *angle);
        if (distance > 1.0e-6) {
            add(QT_TRANSLATE_NOOP("Measurement", "Along X, Y, Z"),
                SizeText({std::abs(to.x - from.x), std::abs(to.y - from.y), std::abs(to.z - from.z)}, unit)
                    .replace(QStringLiteral(" ×"), QStringLiteral(",")));
        }
        out.separation = between.value;
    }
    return out;
}

QString SummaryText(const std::vector<kernel::MeasuredItem>& items, document::LengthUnit unit) {
    QStringList sizes;
    if (items.size() == 1) {
        if (const auto size = kernel::MeasureSize(items.front())) {
            sizes = SizesOf(size.value, unit);
        }
    } else if (items.size() == 2) {
        if (const auto between = kernel::MeasureSeparation(items.front(), items.back())) {
            sizes = SizesBetween(between.value, unit);
        }
    } else if (!items.empty()) {
        return TotalOf(items, unit);
    }
    return sizes.join(QStringLiteral("  ·  "));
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
